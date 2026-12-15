/* Loopback only. Drive deadlines with synthetic monotonic milliseconds. */
#include "../shared/tftp.h"
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char rrq[] = "\0\1config.bin\0OcTeT";
static struct tftp *server;
static struct pollfd fds[2];
static uint64_t now;
static struct sockaddr_in listener, tid;
static unsigned char original[TFTP_LIMIT];

static struct sockaddr_in address(int fd)
{
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	assert(!getsockname(fd, (struct sockaddr *)&addr, &len));
	return addr;
}

static int client(struct in_addr ip)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr = ip };
	assert(fd >= 0 && !bind(fd, (struct sockaddr *)&addr, sizeof(addr)));
	return fd;
}

static int prepare(void)
{
	return tftp_prepare(server, fds, now);
}

static void send_packet(int fd, struct sockaddr_in to, const void *p, size_t n)
{
	prepare();
	assert(sendto(fd, p, n, 0, (struct sockaddr *)&to, sizeof(to)) == (ssize_t)n);
	assert(poll(fds, 2, 500) == 1);
	assert(!tftp_step(server, now));
}

#define SEND(fd, to, packet) send_packet(fd, to, packet, sizeof(packet))

static void expect(int fd, const void *bytes, size_t n)
{
	unsigned char p[517];
	struct sockaddr_in from;
	socklen_t len = sizeof(from);
	struct pollfd ready = { .fd = fd, .events = POLLIN };
	assert(poll(&ready, 1, 500) == 1);
	assert(recvfrom(fd, p, sizeof(p), 0, (struct sockaddr *)&from, &len) == (ssize_t)n);
	assert(from.sin_addr.s_addr == tid.sin_addr.s_addr && from.sin_port == tid.sin_port);
	assert(!memcmp(bytes, p, n));
}

static void quiet(int fd)
{
	struct pollfd ready = { .fd = fd, .events = POLLIN };
	assert(!poll(&ready, 1, 0));
}

static void data(int fd, unsigned block, size_t n)
{
	unsigned char pkt[516] = { 0, 3, 0, block };
	assert(prepare() == 1000);
	if (block == 1)
		tid = address(fds[1].fd);
	assert(tid.sin_port != listener.sin_port);
	memcpy(pkt+4, original + (block-1)*512, n);
	expect(fd, pkt, n+4);
}

static void ack(int fd, unsigned block)
{
	unsigned char pkt[] = {0, 4, 0, block};
	SEND(fd, tid, pkt);
}

static void start(struct in_addr local, struct in_addr peer, size_t n)
{
	unsigned char buf[TFTP_LIMIT];
	memcpy(buf, original, n);
	server = tftp_start("lo", local, 0, peer, buf, n);
	assert(server && prepare() == -1);
	listener = address(fds[0].fd);
	memset(buf, 0, sizeof(buf));
}

int main(void)
{
	struct in_addr local = {htonl(INADDR_LOOPBACK)}, peer = {htonl(0x7f000002)};
	struct in_addr any = {0};
	int a = client(peer), b = client(peer), stranger = client(local);
	for (size_t i = 0; i < sizeof(original); i++)
		original[i] = i*13+7;
	assert(prepare() == -1 && fds[0].fd == -1 && fds[1].fd == -1);
	assert(!tftp_step(NULL, now));
	tftp_stop(NULL);
	assert(!tftp_start("", local, 0, peer, original, 1));
	assert(!tftp_start("lo", any, 0, peer, original, 1));
	assert(!tftp_start("lo", local, 0, any, original, 1));
	assert(!tftp_start("lo", local, 0, peer, NULL, 1));
	assert(!tftp_start("lo", local, 0, peer, original, 0));
	assert(!tftp_start("lo", local, 0, peer, original, TFTP_LIMIT+1));

	start(local, peer, 513);
	SEND(stranger, listener, rrq);
	SEND(a, listener, "\0\2config.bin\0octet");
	SEND(a, listener, "\0\1../config.bin\0octet");
	SEND(a, listener, "\0\1Config.bin\0octet");
	SEND(a, listener, "\0\1config.bin\0netascii");
	SEND(a, listener, "\0\1config.bin\0octet\0blksize\0" "512");
	send_packet(a, listener, rrq, sizeof(rrq)-1);
	char oversized[600] = "\0\1config.bin\0octet";
	SEND(a, listener, oversized);
	assert(prepare() == -1);
	quiet(a);
	quiet(stranger);

	SEND(a, listener, rrq);
	data(a, 1, 512);
	SEND(a, listener, rrq);
	assert(address(fds[1].fd).sin_port == tid.sin_port);
	data(a, 1, 512);
	SEND(b, listener, rrq);
	quiet(b);
	ack(b, 1);
	static const char error[] = "\0\5\0\5Unknown transfer ID";
	expect(b, error, sizeof(error));
	ack(stranger, 1);
	quiet(stranger);
	SEND(a, tid, "\0\4\0\1");
	send_packet(a, listener, "\0\4\0\1", 4);
	ack(a, 2);
	quiet(a);
	ack(a, 1);
	data(a, 2, 1);
	ack(a, 1);
	SEND(a, listener, rrq);
	quiet(a);
	now += 999;
	assert(prepare() == 1 && !tftp_step(server, now));
	quiet(a);
	now++;
	assert(prepare() == 0 && !tftp_step(server, now));
	data(a, 2, 1);
	ack(a, 2);
	assert(prepare() == -1);
	SEND(b, listener, rrq);
	data(b, 1, 512);
	for (int i = 0; i < 4; i++) {
		now += 1000;
		ack(b, 0);
		data(b, 1, 512);
	}
	now += 1000;
	assert(!tftp_step(server, now) && prepare() == -1);
	quiet(b);
	SEND(a, listener, rrq);
	data(a, 1, 512);
	SEND(a, tid, "\0\5\0\0abort");
	assert(prepare() == -1);
	tftp_stop(server);

	/* A terminal packet and a queued RRQ must expose the idle state
	 * to the caller before another transfer can start. */
	for (int aborting = 0; aborting <= 1; aborting++) {
		static const char cancel[] = "\0\5\0\0abort";
		static const char final[] = {0, 4, 0, 1};
		const char *packet = aborting ? cancel : final;
		size_t len = aborting ? sizeof(cancel) : sizeof(final);
		start(local, peer, 1);
		SEND(a, listener, rrq);
		data(a, 1, 1);
		assert(sendto(a, packet, len, 0, (struct sockaddr *)&tid, sizeof(tid)) == (ssize_t)len);
		assert(sendto(b, rrq, sizeof(rrq), 0, (struct sockaddr *)&listener,
		              sizeof(listener)) == sizeof(rrq));
		assert(poll(fds, 2, 500) == 2);
		assert(!tftp_step(server, now) && prepare() == -1);
		quiet(b);
		tftp_stop(server);
	}

	/* Duplicate RRQs consume the retry budget even before the deadline. */
	start(local, peer, TFTP_BLOCK);
	SEND(a, listener, rrq);
	data(a, 1, TFTP_BLOCK);
	for (int i = 0; i < 4; i++) {
		now += 999;
		SEND(a, listener, rrq);
		data(a, 1, TFTP_BLOCK);
	}
	SEND(a, listener, rrq);
	quiet(a);
	assert(prepare() == -1);
	tftp_stop(server);

	for (size_t size = 1; size <= TFTP_LIMIT; size++) {
		start(local, peer, size);
		SEND(a, listener, rrq);
		for (unsigned j = 0; j <= size / TFTP_BLOCK; j++) {
			size_t left = size - j * TFTP_BLOCK;
			data(a, j+1, left < TFTP_BLOCK ? left : TFTP_BLOCK);
			ack(a, j+1);
		}
		assert(prepare() == -1);
		quiet(a);
		tftp_stop(server);
	}
	close(a);
	close(b);
	close(stranger);
	puts("TFTP loopback passed");
}
