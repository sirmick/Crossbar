#define _GNU_SOURCE
#include "../shared/tftp.h"
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { DATA = 3, ACK = 4, ERROR = 5, RETRIES = 4, INTERVAL = 1000 };

struct tftp {
	int listener, transfer;
	char iface[IF_NAMESIZE];
	struct sockaddr_in local, client;
	uint64_t deadline;
	unsigned retries, block;
#if defined(SIM_ROUTED_RAM) || defined(MANAGED_APPLY)
	unsigned sent;
#endif
	size_t len;
	unsigned char bytes[TFTP_LIMIT];
};

static int endpoint(const struct tftp *s, uint16_t port)
{
	struct sockaddr_in addr = s->local;
	addr.sin_port = htons(port);
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, s->iface, strlen(s->iface)+1) ||
	    bind(fd, (struct sockaddr *)&addr, sizeof(addr))) {
		int err = errno;
		close(fd);
		errno = err;
		return -1;
	}
	return fd;
}

static int unicast(struct in_addr addr)
{
	uint32_t ip = ntohl(addr.s_addr);
	return (ip >> 24) && (ip >> 24) < 224;
}

struct tftp *tftp_start(const char *iface, struct in_addr local, uint16_t port,
                        struct in_addr peer, const void *data, size_t len)
{
	if (!iface || !*iface || strlen(iface) >= IF_NAMESIZE ||
	    !unicast(local) || !unicast(peer) || !data || !len || len > TFTP_LIMIT) {
		errno = EINVAL;
		return NULL;
	}
	struct tftp *s = calloc(1, sizeof(*s));
	if (!s)
		return NULL;
	strcpy(s->iface, iface);
	s->local.sin_family = AF_INET;
	s->local.sin_addr = local;
	s->client.sin_addr = peer;
	s->transfer = -1;
	s->listener = endpoint(s, port);
	if (s->listener < 0) {
		int err = errno;
		free(s);
		errno = err;
		return NULL;
	}
	memcpy(s->bytes, data, len);
	s->len = len;
	return s;
}

static void finish(struct tftp *s)
{
	close(s->transfer);
	s->transfer = -1;
}

void tftp_stop(struct tftp *s)
{
	if (s) {
		if (s->transfer >= 0)
			finish(s);
		close(s->listener);
		free(s);
	}
}

int tftp_prepare(const struct tftp *s, struct pollfd fds[2], uint64_t now)
{
	fds[0] = (struct pollfd){ .fd = s ? s->listener : -1, .events = POLLIN };
	fds[1] = (struct pollfd){ .fd = s ? s->transfer : -1, .events = POLLIN };
	if (fds[1].fd < 0)
		return -1;
	return now >= s->deadline ? 0 : (int)(s->deadline - now);
}

static int transmit(struct tftp *s, uint64_t now)
{
	unsigned char pkt[4 + TFTP_BLOCK] = {0, DATA, 0, s->block};
	size_t offset = (s->block - 1) * TFTP_BLOCK;
	size_t n = s->len - offset;
	if (n > TFTP_BLOCK)
		n = TFTP_BLOCK;
	memcpy(pkt + 4, s->bytes + offset, n);
	s->deadline = now + INTERVAL;
	ssize_t sent = sendto(s->transfer, pkt, n+4, 0, (struct sockaddr *)&s->client,
	                      sizeof(s->client));
#if defined(SIM_ROUTED_RAM) || defined(MANAGED_APPLY)
	if (sent == (ssize_t)n+4)
		s->sent = s->block;
#endif
	if (sent < 0 && errno != EAGAIN && errno != EINTR &&
	    errno != ENOBUFS)
		return -1;
	return 0;
}

static int retry(struct tftp *s, uint64_t now)
{
	if (s->retries == RETRIES) {
		finish(s);
		return 0;
	}
	s->retries++;
	return transmit(s, now);
}

/* No options. Match the entire datagram including the final NUL. */
static int request(const unsigned char *p, ssize_t n)
{
	static const char prefix[] = "\0\1" TFTP_NAME;
	return n == (ssize_t)(sizeof(prefix) + sizeof("octet")) &&
	       !memcmp(p, prefix, sizeof(prefix)) &&
	       !strncasecmp((const char *)p + sizeof(prefix), "octet", 5) && !p[n-1];
}

static int receive_one(struct tftp *s, int fd, uint64_t now)
{
	unsigned char p[TFTP_BLOCK + 4];
	struct sockaddr_in from;
	socklen_t size = sizeof(from);
	ssize_t n = recvfrom(fd, p, sizeof(p), MSG_TRUNC, (struct sockaddr *)&from, &size);
	if (n < 0)
		return errno == EAGAIN || errno == EINTR ? 0 : -1;
	if (from.sin_addr.s_addr != s->client.sin_addr.s_addr || !from.sin_port ||
	    n > (ssize_t)sizeof(p))
		return 0;

	if (fd == s->listener) {
		if (!request(p, n))
			return 0;
		if (s->transfer >= 0) {
			if (from.sin_port == s->client.sin_port && s->block == 1)
				return retry(s, now);
			return 0;
		}
		s->transfer = endpoint(s, 0);
		if (s->transfer < 0)
			return -1;
		s->client = from;
		s->block = 1;
	} else {
		if (from.sin_port != s->client.sin_port) {
			static const char unknown[] = "\0\5\0\5Unknown transfer ID";
			if (n >= 4 && !p[0] && p[1] != ERROR)
				(void)sendto(fd, unknown, sizeof(unknown), 0,
				             (struct sockaddr *)&from, size);
			return 0;
		}
		if (n >= 5 && !p[0] && p[1] == ERROR && !p[n-1]) {
			finish(s);
			return 0;
		}
		/* Ignore duplicate ACKs. Only a timeout resends subsequent DATA. */
		if (n != 4 || p[0] || p[1] != ACK || p[2] || p[3] != s->block)
			return 0;
#if defined(SIM_ROUTED_RAM) || defined(MANAGED_APPLY)
		if (s->sent != s->block)
			return 0;
#endif
		/* Equality requires a final empty DATA block. */
		if (s->block * TFTP_BLOCK > s->len) {
			finish(s);
#if defined(SIM_ROUTED_RAM) || defined(MANAGED_APPLY)
			return 1; /* Only a final ACK authorizes confirmation. */
#else
			return 0;
#endif
		}
		s->block++;
	}
	s->retries = 0;
	return transmit(s, now);
}

int tftp_step(struct tftp *s, uint64_t now)
{
	if (!s)
		return 0;
	if (s->transfer >= 0) {
		int result = receive_one(s, s->transfer, now);
		if (result)
			return result;
		/* Let the owner withdraw this offer before any queued RRQ. */
		if (s->transfer < 0)
			return 0;
	}
	if (receive_one(s, s->listener, now))
		return -1;
	if (s->transfer >= 0 && now >= s->deadline)
		return retry(s, now);
	return 0;
}
