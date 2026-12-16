/* Test-only ctypes boundary. Keep publication and apply layouts private to C.
 * One synthetic enrollment, one attempt, elapsed simulator milliseconds. */
#include "apply.h"
#include "sha256.h"
#include <string.h>

static struct apply peer;

int publish_fixture(const unsigned char *data, int length, unsigned char *digest)
{
	struct publication p = { .revision = 1 };
	if (length <= 8 || (size_t)length > sizeof p.data)
		return 0;
	peer = (struct apply){0};
	p.length = length;
	memcpy(p.data, data, p.length);
	sha256(p.data, p.length, p.digest);
	memcpy(digest, p.digest, sizeof p.digest);
	return apply_publish(&peer, &p) && peer.status == APPLY_IDLE && !peer.id;
}

int start_trial(void)
{
	return apply_start(&peer, peer.desired.revision, APPLY_L2, 0, false);
}

int response(int id, int routed, int ms)
{
	return apply_response(&peer, id, routed ? APPLY_IP : APPLY_L2, ms);
}

int confirmed(int id, int ms)
{
	return apply_result(&peer, id, APPLY_L2, ms, APPLY_RAM) &&
	       peer.status == APPLY_RAM && peer.confirmed.revision == peer.desired.revision;
}

int expired(int id, int ms)
{
	apply_tick(&peer, ms);
	/* Verified firmware undo arrives after the controller's dispatch deadline. */
	return !apply_result(&peer, id, APPLY_L2, ms, APPLY_FAILED) &&
	       peer.status == APPLY_EXPIRED && !peer.confirmed.revision;
}

int uncertain(int id, int ms)
{
	apply_tick(&peer, ms);
	return !apply_result(&peer, id, APPLY_L2, ms, APPLY_FAILED) &&
	       peer.status == APPLY_UNCERTAIN && !peer.confirmed.revision;
}

int interrupted(int id)
{
	apply_interrupt(&peer);
	return peer.id == (uint64_t)id && peer.status == APPLY_UNCERTAIN &&
	       !peer.confirmed.revision;
}
