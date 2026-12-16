#include "apply.h"
#include <assert.h>
#include <stdio.h>

/* Stand-ins for verified publication_load output. No codec or wire I/O. */
static void exercise(enum apply_path path)
{
	struct apply a = {0};
	struct publication p = {.revision = 1, .length = TFTP_LIMIT, .data = {42}};
	enum apply_path other = path == APPLY_IP ? APPLY_L2 : APPLY_IP;

	assert(!apply_start(&a, 1, path, 0, false));
	assert(apply_publish(&a, &p));
	p.data[0]++;
	assert(!apply_publish(&a, &p));
	assert(!apply_start(&a, 1, APPLY_OFFLINE, 0, false));
	assert(!apply_start(&a, 2, path, 0, false));
	apply_interrupt(&a);
	apply_tick(&a, 100);
	assert(a.status == APPLY_IDLE && !a.id);

	uint64_t id = apply_start(&a, 1, path, 100, false);
	assert(id && a.status == APPLY_PENDING);
	p.revision++;
	assert(!apply_publish(&a, &p));
	assert(!apply_start(&a, 1, path, 101, false));
	assert(!apply_start(&a, 2, other, 101, true));
	assert(!apply_result(&a, id, path, 102, APPLY_RAM));
	assert(!apply_response(&a, id, other, 103));
	assert(!apply_response(&a, id + 1, path, 104));
	assert(apply_response(&a, id, path, 105));
	assert(!apply_response(&a, id, path, 106));
	assert(!apply_publish(&a, &p));
	assert(!apply_result(&a, id, other, 107, APPLY_PERSISTED));
	assert(!apply_result(&a, id, path, 108, APPLY_IDLE));
	assert(apply_result(&a, id, path, 109, APPLY_RAM));
	assert(!apply_result(&a, id, path, 110, APPLY_PERSISTED));
	assert(apply_publish(&a, &p));
	assert(a.status == APPLY_RAM && a.attempted_revision == 1);
	assert(a.confirmed.revision == 1 && a.confirmed.data[0] == 42);

	/* No path response, including one arriving exactly at expiry. */
	id = apply_start(&a, 2, path, 200, false);
	assert(id && !apply_response(&a, id, path, 60200));
	/* Trial began five seconds after dispatch. Expiry can precede undo. */
	assert(!apply_start(&a, 2, path, 60201, false));
	assert(!apply_result(&a, id, path, 65200, APPLY_FAULT));
	assert(!apply_start(&a, 2, path, 65201, false));
	assert(!apply_start(&a, 2, APPLY_OFFLINE, 65202, true));
	apply_tick(&a, 70000);
	assert(a.status == APPLY_EXPIRED && a.id == id);

	/* Lost confirmation or final reply. Neither implies a save. */
	uint64_t retry = apply_start(&a, 2, path, 70000, true);
	assert(retry && retry != id);
	assert(!apply_response(&a, id, path, 70001));
	assert(apply_response(&a, retry, path, 70002));
	assert(!apply_result(&a, retry, path, 130000, APPLY_PERSISTED));
	assert(a.status == APPLY_UNCERTAIN && a.confirmed.revision == 1);
	assert(!apply_start(&a, 2, path, 130001, false));

	/* Controller restart from checkpoint. */
	id = apply_start(&a, 2, path, 130002, true);
	assert(id);
	struct apply restored = a;
	apply_interrupt(&restored);
	apply_interrupt(&restored);
	apply_tick(&restored, 200000);
	assert(restored.status == APPLY_UNCERTAIN && restored.id == id);
	assert(!apply_response(&restored, id, path, 200001));
	a = restored;
	retry = apply_start(&a, 2, path, 200002, true);
	assert(retry && apply_response(&a, retry, path, 200003));
	assert(!apply_result(&a, id, path, 200004, APPLY_PERSISTED));
	assert(apply_result(&a, retry, path, 200005, APPLY_UNCERTAIN));
	assert(a.confirmed.revision == 1);
	id = apply_start(&a, 2, path, 200006, true);
	assert(id && apply_response(&a, id, path, 200007));
	assert(apply_result(&a, id, path, 200008, APPLY_PERSISTED));
	assert(a.status == APPLY_PERSISTED && a.confirmed.revision == 2);

	/* Switch reboot after the confirmation was sent. */
	p.revision++;
	assert(apply_publish(&a, &p));
	id = apply_start(&a, 3, path, 200009, false);
	assert(id && apply_response(&a, id, path, 200009));
	apply_interrupt(&a);
	assert(!apply_result(&a, id, path, 200010, APPLY_PERSISTED));
	assert(a.status == APPLY_UNCERTAIN && a.id == id);
	id = apply_start(&a, 3, path, 200010, true);
	assert(id && apply_result(&a, id, path, 200010, APPLY_FAILED));
	assert(a.status == APPLY_FAILED && a.confirmed.revision == 2);
	id = apply_start(&a, 3, path, 200011, false);
	assert(id && apply_result(&a, id, path, 200012, APPLY_FAULT));
	apply_interrupt(&a);
	assert(!apply_start(&a, 3, path, 200013, true));
	assert(a.status == APPLY_FAULT && a.confirmed.revision == 2);
}

int main(void)
{
	struct apply a = {0};
	struct publication p = {.revision = 1, .length = TFTP_LIMIT + 1};
	assert(!apply_publish(&a, &p));
	p.length = TFTP_LIMIT;
	assert(apply_publish(&a, &p));
	assert(!apply_start(&a, 1, APPLY_IP, UINT64_MAX, false));
	a.id = UINT64_MAX;
	assert(!apply_start(&a, 1, APPLY_IP, 0, false));
	exercise(APPLY_L2);
	exercise(APPLY_IP);
	puts("Apply decisions passed (synthetic L2 and IP)");
	return 0;
}
