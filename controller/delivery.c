#define _GNU_SOURCE
#include "delivery.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t milliseconds(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC,&ts)) return UINT64_MAX;
	return (uint64_t)ts.tv_sec*1000 + ts.tv_nsec/1000000;
}

static void stop(struct delivery *d)
{
	tftp_stop(d->service);
	d->service=NULL;
}

static int same_directory(int parent, const char *name, int fd)
{
	struct stat path, held;
	return !fstatat(parent,name,&path,AT_SYMLINK_NOFOLLOW) && !fstat(fd,&held) &&
	       held.st_dev==path.st_dev && held.st_ino==path.st_ino &&
	       held.st_uid==geteuid() && !(held.st_mode & 077);
}

static int matches(int dir, const char *name, const void *expected, size_t len)
{
	uint8_t buf[RC_KEY];
	struct stat st;
	int fd=openat(dir,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
	if (fd<0) return 0;
	int ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() &&
	       !(st.st_mode & 077) && st.st_size==(off_t)len && len<=sizeof buf &&
	       read(fd,buf,len)==(ssize_t)len && !memcmp(buf,expected,len);
	close(fd);
	return ok;
}

static int absent(int dir, const char *name)
{
	struct stat st;
	return fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT;
}

/* Never follow a replaced directory or adopt a new credential online. */
static int eligible(struct delivery *d, uint64_t now)
{
	if (now<d->expires && same_directory(AT_FDCWD,d->registry_path,d->registry) &&
	    same_directory(d->registry,d->device,d->dir) &&
	    absent(d->dir,"pending") && absent(d->dir,"discovered") &&
	    matches(d->dir,"passkey",d->key,RC_KEY) &&
	    (d->provisioned ? matches(d->dir,"mode","static",6) :
	     (matches(d->dir,"mode","udp",3) &&
	      matches(d->registry,"controller-id",d->identity,6)))) return 1;
	d->expires=0;
	stop(d);
	return 0;
}

void delivery_checkin(struct delivery *d, struct in_addr peer, const uint8_t *identity,
                      int provisioned, uint64_t expires)
{
	if (peer.s_addr!=d->peer.s_addr || milliseconds()>=d->expires) stop(d);
	d->peer=peer;
	d->identity=identity;
	d->provisioned=provisioned;
	d->expires=expires;
}

static int current(struct delivery *d, uint64_t now)
{
	if (!d->service || !eligible(d,now)) return 0;
	if (now<d->deadline && publication_current(d->dir,&d->snapshot)==1) return 1;
	stop(d);
	return 0;
}

void delivery_query(struct delivery *d, int udp, const struct sockaddr_in *source,
                    const struct rc_query *q)
{
	/* rtlpgd has checked interface, address class, client port and MAC. */
	const struct rc_packet *p=&q->control.p;
	uint64_t now=milliseconds();
	if (!d->port || now>=d->expires || now<d->next_query ||
	    source->sin_addr.s_addr!=d->peer.s_addr || !RC_VALID(p) ||
	    p->kind!=RC_QUERY || memcmp(p->key,d->key,RC_KEY) ||
	    memcmp(p->reserved,d->identity,6)) return;
	d->next_query=now+1000;
	if (!d->service && !eligible(d,now)) return;

	uint64_t revision=0;
	for (unsigned i=0;i<8;i++) revision=(revision<<8)|q->revision[i];
	struct publication *pub=&d->snapshot;
	/* Repeated offers share the original deadline and transfer. */
	if (!current(d,now) && (!d->expires ||
	    publication_load(d->dir,d->mac,d->key,pub))) return;
	if (revision>=pub->revision || memcmp(q->machine,pub->machine,RC_MACHINE_LEN) ||
	    memcmp(q->build,pub->build,RC_BUILD_LEN)) {
		stop(d);
		return;
	}
	if (!d->service) {
		d->service=tftp_start(d->iface,d->local,d->port,d->peer,pub->data,pub->length);
		if (!d->service) return;
		d->deadline=now+15000;
	}
	if (!current(d,milliseconds())) return;
	struct rc_revision reply={.offer=*q};
	reply.offer.control.p.kind=RC_REVISION;
	memset(reply.offer.control.p.key,0,RC_KEY);
	for (unsigned i=0;i<8;i++) reply.offer.revision[7-i]=pub->revision>>(8*i);
	reply.length[0]=pub->length>>8;
	reply.length[1]=pub->length;
	reply.port[0]=d->port>>8;
	reply.port[1]=d->port;
	memcpy(reply.digest,pub->digest,sizeof reply.digest);
	if (sendto(udp,&reply,sizeof reply,0,(const void *)source,sizeof *source)!=sizeof reply)
		stop(d);
}

int delivery_prepare(struct delivery *d, struct pollfd slots[2])
{
	uint64_t now=milliseconds();
	int timeout=tftp_prepare(d->service,slots,now);
	if (timeout<0 || timeout>1000) timeout=1000;
	if (d->service) {
		uint64_t end=d->expires<d->deadline ? d->expires : d->deadline;
		if (now>=end) return 0;
		if (end-now<(unsigned)timeout) timeout=end-now;
	}
	return timeout;
}

void delivery_step(struct delivery *d)
{
	if (!d->service || !current(d,milliseconds())) return;
	struct pollfd slots[2];
	uint64_t now=milliseconds();
	int active=tftp_prepare(d->service,slots,now)>=0;
	/* Release the listener on completion, client error or retry exhaustion. */
	if (now>=d->expires || now>=d->deadline || tftp_step(d->service,now)<0 ||
	    (active && tftp_prepare(d->service,slots,now)<0)) stop(d);
}
