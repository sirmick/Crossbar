#ifndef RTLPG_TFTP_H
#define RTLPG_TFTP_H

#define TFTP_NAME "config.bin"
#define TFTP_BLOCK 512
#define TFTP_LIMIT 4096
#define TFTP_PORT 69

#ifndef __SDCC
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stddef.h>

struct tftp;

/* Linux, single event loop. NULL means disabled. Pass concrete IPv4 addresses,
 * host-order port (0 for ephemeral), and a verified, nonsecret snapshot.
 * Returns a private copy or NULL with errno. Stop before replacing/revoking. */
struct tftp *tftp_start(const char *iface, struct in_addr local, uint16_t port,
                        struct in_addr peer, const void *data, size_t len);
void tftp_stop(struct tftp *s);

/* Before each poll, fill two slots (listener, transfer) and return timeout
 * in ms (-1 for none). Use monotonic milliseconds for both calls. Call step
 * with fresh time after every wake including timeout, while still eligible.
 * Step consumes at most one datagram per socket. On -1 stop the service. */
int tftp_prepare(const struct tftp *s, struct pollfd fds[2], uint64_t now);
int tftp_step(struct tftp *s, uint64_t now);
#endif
#endif
