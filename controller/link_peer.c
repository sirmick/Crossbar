/* Offline M4 simulator peer. One process owns one synthetic enrollment,
 * one record workspace and one explicit Apply. No sockets or disk state. */
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include "apply.h"
#include "sha256.h"
#include "../crypto/record.h"
#include "../shared/m4_link.h"

_Static_assert(M4_HEADER + M4_BLOCK <= PROBE_LIMIT, "block size");
static struct apply trial;
static enum apply_path path;
static uint8_t hello[46], revision[8];
static bool started, online, offered;
static size_t offset;

static bool run(uint8_t op)
{
	record_job = op;
	for (unsigned i = 0; i < 1024; ++i) {
		record_step();
		if (record_job != RECORD_BUSY) return record_job == RECORD_DONE;
	}
	return false;
}

static bool zero(const uint8_t *p, size_t n)
{
	while (n--) if (*p++) return false;
	return true;
}

static size_t handshake(void)
{
	if (record_len != sizeof hello || record_frame[4] != 1 ||
	    memcmp(record_frame + 5, record_context, 6) ||
	    zero(record_frame + 11, 16) || !zero(record_frame + 27, 19))
		return 0;
	if (started) {
		/* Re-send the same public reply without resetting counters. */
		if (online || memcmp(hello + 11, record_frame + 11, 16)) return 0;
	} else {
		memcpy(record_salt, record_frame + 11, 16);
		if (getrandom(record_salt + 16, 16, 0) != 16 || zero(record_salt + 16, 16))
			return 0;
		memcpy(hello, record_frame, 27);
		hello[4] = 2;
		memcpy(hello + 27, record_salt + 16, 16);
		if (!run(RECORD_START)) return 0;
		started = true;
	}
	memcpy(record_frame, hello, sizeof hello);
	return sizeof hello;
}

static size_t exchange(uint64_t now)
{
	uint8_t *b = record_frame + RECORD_HEADER;
	const struct publication *p = &trial.desired;
	if (record_len < sizeof hello) return 0;
	if (!memcmp(record_frame, "RTM4", 4)) return handshake();
	if (!started || !run(RECORD_OPEN) || record_len < M4_HEADER ||
	    !zero(b + 2, 4) || !zero(b + 14, 8)) return 0;
	uint8_t kind = b[0];
	if (record_len != M4_HEADER + (kind == M4_QUERY ? 64 : 0)) return 0;
	apply_tick(&trial, now);
	if (kind == M4_PING) {
		if (!zero(b + 1, M4_HEADER - 1)) return 0;
		online = true;
	} else if (trial.status != APPLY_PENDING) {
		return 0;
	} else if (kind == M4_QUERY) {
		if (offered || !zero(b + 1, M4_HEADER - 1) ||
		    memcmp(b + M4_HEADER, p->machine, 32) ||
		    memcmp(b + M4_HEADER + 32, p->build, 32)) return 0;
		offered = true;
		memcpy(b + 6, revision, 8);
		b[14] = p->length >> 8;
		b[15] = p->length;
		memcpy(b + M4_HEADER, p->digest, 32);
		record_len = M4_HEADER + 32;
	} else {
		if (!offered || memcmp(b + 6, revision, 8) ||
		    b[1] != (offset + M4_BLOCK - 1) / M4_BLOCK) return 0;
		if (kind == M4_GET && offset < p->length) {
			size_t n = p->length - offset;
			if (n > M4_BLOCK) n = M4_BLOCK;
			memcpy(b + M4_HEADER, p->data + offset, n);
			offset += n;
			record_len += n;
		} else if (kind != M4_APPLIED || offset != p->length ||
		           !apply_response(&trial, trial.id, path, now)) return 0;
		/* No persistence claim. The protocol has no final save receipt. */
	}
	b[0] |= 128;
	memcpy(b + 2, record_frame + 4, 4);
	return run(RECORD_SEAL) ? record_len : 0;
}

static uint64_t number(const uint8_t *p, size_t n)
{
	uint64_t v = 0;
	while (n--) v = (v << 8) | *p++;
	return v;
}

static bool read_exact(void *p, size_t n)
{
	return fread(p, 1, n, stdin) == n;
}

static bool setup(void)
{
	struct publication p = {0};
	uint8_t len[2];
	if (!read_exact(record_context, 7) || !read_exact(record_root, 16) ||
	    !read_exact(p.machine, sizeof p.machine) || !read_exact(p.build, sizeof p.build) ||
	    !read_exact(revision, 8) || !read_exact(len, 2)) return false;
	if (record_context[6] != 1 && record_context[6] != 2) return false;
	path = record_context[6] == 1 ? APPLY_L2 : APPLY_IP;
	record_role = 1;
	p.revision = number(revision, 8);
	p.length = number(len, 2);
	if (p.length <= 8 || p.length > sizeof p.data || !read_exact(p.data, p.length))
		return false;
	sha256(p.data, p.length, p.digest);
	return apply_publish(&trial, &p);
}

int main(void)
{
	if (!setup()) return 1;
	uint64_t last = 0;
	for (;;) {
		/* Private pipe envelope. Empty input frame represents the local
		 * operator action and cannot originate in a network packet. */
		uint8_t h[10];
		size_t n = fread(h, 1, sizeof h, stdin);
		if (!n && feof(stdin)) return 0;
		if (n != sizeof h) return 1;
		uint64_t now = number(h, 8);
		record_len = number(h + 8, 2);
		if (now < last || record_len > sizeof record_frame) return 1;
		last = now;
		if (!record_len) {
			if (!online || trial.id || !apply_start(&trial, trial.desired.revision,
			                                        path, now, false)) return 1;
			continue;
		}
		if (!read_exact(record_frame, record_len)) return 1;
		n = exchange(now);
		uint8_t len[] = {n >> 8, n};
		if (fwrite(len, 1, 2, stdout) != 2 ||
		    fwrite(record_frame, 1, n, stdout) != n || fflush(stdout)) return 1;
	}
}
