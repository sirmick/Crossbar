#include "apply.h"

/* Conservative controller budget from dispatch. The switch still enforces
 * its own rollback deadline from RAM apply. */
#define APPLY_WINDOW_MS 60000

static bool live(const struct apply *a)
{
	return a->status == APPLY_PENDING || a->status == APPLY_CONFIRMING;
}

bool apply_publish(struct apply *a, const struct publication *p)
{
	if (live(a) || p->revision <= a->desired.revision ||
	    !p->length || p->length > TFTP_LIMIT)
		return false;
	a->desired = *p;
	return true;
}

uint64_t apply_start(struct apply *a, uint64_t revision, enum apply_path path,
                     uint64_t now, bool inspected)
{
	if (live(a) || a->status == APPLY_FAULT ||
	    ((a->status == APPLY_EXPIRED || a->status == APPLY_UNCERTAIN) && !inspected) ||
	    (path != APPLY_L2 && path != APPLY_IP) ||
	    !revision || revision != a->desired.revision ||
	    now > UINT64_MAX - APPLY_WINDOW_MS || a->id == UINT64_MAX)
		return 0;
	a->status = APPLY_PENDING;
	a->path = path;
	a->attempted_revision = revision;
	a->deadline_ms = now + APPLY_WINDOW_MS;
	return ++a->id;
}

void apply_tick(struct apply *a, uint64_t now)
{
	if (live(a) && now >= a->deadline_ms)
		a->status = a->status == APPLY_PENDING ? APPLY_EXPIRED : APPLY_UNCERTAIN;
}

void apply_interrupt(struct apply *a)
{
	if (live(a))
		a->status = APPLY_UNCERTAIN;
}

static bool matches(struct apply *a, uint64_t id, enum apply_path path, uint64_t now)
{
	apply_tick(a, now);
	return live(a) && id == a->id && path == a->path;
}

bool apply_response(struct apply *a, uint64_t id, enum apply_path path, uint64_t now)
{
	if (!matches(a, id, path, now) || a->status != APPLY_PENDING)
		return false;
	a->status = APPLY_CONFIRMING;
	return true;
}

bool apply_result(struct apply *a, uint64_t id, enum apply_path path,
                  uint64_t now, enum apply_status result)
{
	if (!matches(a, id, path, now))
		return false;
	switch (result) {
	case APPLY_RAM:
	case APPLY_PERSISTED:
		if (a->status != APPLY_CONFIRMING)
			return false;
		a->confirmed = a->desired;
		break;
	case APPLY_FAILED:
	case APPLY_FAULT:
	case APPLY_UNCERTAIN:
		break;
	default:
		return false;
	}
	a->status = result;
	return true;
}
