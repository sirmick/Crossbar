#define _GNU_SOURCE
#include "delivery.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef MANAGED_APPLY
#define REQUEST_KIND RC_DEPLOY_QUERY
#else
#define REQUEST_KIND RC_QUERY
#endif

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
	d->deadline=0;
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
	    (d->l2 ? matches(d->dir,"mode","l2",2) :
	     d->provisioned ? matches(d->dir,"mode","static",6) :
	     (matches(d->dir,"mode","udp",3) &&
	      matches(d->registry,"controller-id",d->identity,6)))) return 1;
	d->expires=0;
	stop(d);
	return 0;
}

void delivery_checkin(struct delivery *d, struct in_addr peer, const uint8_t *identity,
                      int provisioned, uint64_t expires)
{
	int changed=peer.s_addr!=d->peer.s_addr || milliseconds()>=d->expires;
	if (changed) stop(d);
#ifdef WITH_APPLY
	if (!expires || changed) apply_interrupt(&d->trial);
#endif
	d->peer=peer;
	d->identity=identity;
	d->provisioned=provisioned;
	d->expires=expires;
}

static int current(struct delivery *d, uint64_t now)
{
	if (!d->deadline || !eligible(d,now)) return 0;
	if (now<d->deadline && publication_current(d->dir,&d->snapshot)==1) {
		/* Reads can block past the offer or check-in deadline. */
		now=milliseconds();
		if (now<d->deadline && now<d->expires) return 1;
	}
	stop(d);
	return 0;
}

static struct rc_revision offer(const struct delivery *d, const struct rc_query *q)
{
	const struct publication *pub=&d->snapshot;
	struct rc_revision reply={.offer=*q};
	reply.offer.control.p.kind=RC_REVISION;
	memset(reply.offer.control.p.key,0,RC_KEY);
	for (unsigned i=0;i<8;i++) reply.offer.revision[7-i]=pub->revision>>(8*i);
	reply.length[0]=pub->length>>8;
	reply.length[1]=pub->length;
	reply.port[0]=d->port>>8;
	reply.port[1]=d->port;
	memcpy(reply.digest,pub->digest,sizeof reply.digest);
	return reply;
}

#ifdef WITH_APPLY
static bool valid_sequence(const struct rc_packet *p)
{
#ifdef MANAGED_APPLY
	return p->seq[0] || p->seq[1];
#else
	return !p->seq[0] && p->seq[1]==1;
#endif
}
#endif

#ifdef WITH_ROUTED_APPLY
static bool pending(struct delivery *d);
#endif

void delivery_query(struct delivery *d, int udp, const struct sockaddr_in *source,
                    const struct rc_query *q)
{
	/* rtlpgd has checked interface, address class, client port and MAC. */
	const struct rc_packet *p=&q->control.p;
	uint64_t now=milliseconds();
	if (!d->port || now>=d->expires || now<d->next_query ||
	    source->sin_addr.s_addr!=d->peer.s_addr || !RC_VALID(p) ||
	    p->kind!=REQUEST_KIND || memcmp(p->key,d->key,RC_KEY) ||
	    memcmp(p->reserved,d->identity,6)) return;
#ifdef WITH_ROUTED_APPLY
	if (source->sin_port!=htons(RC_CLIENT_PORT) || memcmp(q->control.mac,d->mac,6) ||
	    d->expected.control.p.kind || !valid_sequence(p) ||
	    memcmp(q->revision,(uint8_t[8]){0},8) || !pending(d)) return;
#endif
	d->next_query=now+1000;
	if (!d->service && !eligible(d,now)) return;

	uint64_t revision=0;
	for (unsigned i=0;i<8;i++) revision=(revision<<8)|q->revision[i];
	struct publication *pub=&d->snapshot;
#ifndef WITH_ROUTED_APPLY
	/* Repeated offers share the original deadline and transfer. */
	if (!current(d,now) && (!d->expires ||
	    publication_load(d->dir,d->mac,d->key,0,pub))) return;
#endif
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
	struct rc_revision reply=offer(d,q);
#ifdef WITH_ROUTED_APPLY
	d->expected.control=reply.offer.control;
	d->expected.control.p.kind=RC_APPLIED;
	memcpy(d->expected.revision,reply.offer.revision,8);
#endif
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

#ifdef WITH_APPLY
/* The caller already checked the transport and MAC. An eligible peer
 * re-registering invalidates the trial even when its ACK is throttled. */
bool delivery_m1_reply(struct delivery *d, const struct rc_packet *p, bool throttled)
{
	if (!RC_VALID(p)) return false;
	if (d->expires && p->kind==RC_REGISTER &&
	    !memcmp(p->key,d->key,RC_KEY) && !memcmp(p->reserved,(uint8_t[6]){0},6)) {
		d->expires=0;
		stop(d);
		apply_interrupt(&d->trial);
	}
	return !throttled;
}

/* A constructed DATA reply counts only if sendto succeeds. The event
 * loop reports failure before processing any subsequent frame. */
void delivery_send_failed(struct delivery *d)
{
	stop(d);
	apply_interrupt(&d->trial);
}

static bool trial_path(const struct delivery *d)
{
#ifdef WITH_L2_APPLY
	if (d->l2 && !d->port) return true;
#endif
#ifdef WITH_ROUTED_APPLY
	if (!d->l2 && d->port && d->provisioned) return true;
#endif
	return false;
}

/* Never reload the target on QUERY or mutate an active transfer on re-arm. */
#ifdef MANAGED_APPLY
bool delivery_arm_revision(struct delivery *d, uint64_t revision, bool inspected)
{
	apply_tick(&d->trial,milliseconds());
	if (d->trial.status!=APPLY_IDLE &&
	    (!inspected || (d->trial.status!=APPLY_EXPIRED && d->trial.status!=APPLY_UNCERTAIN)))
		return false;
#else
bool delivery_arm(struct delivery *d)
{
	const uint64_t revision=1;
	const bool inspected=false;
	if (d->trial.id) return false;
#endif
	if (!trial_path(d) || !eligible(d,milliseconds()) ||
	    publication_load(d->dir,d->mac,d->key,d->l2,&d->snapshot) ||
	    d->snapshot.revision!=revision || !eligible(d,milliseconds()) ||
	    !publication_current(d->dir,&d->snapshot)) return false;
	uint64_t now=milliseconds();
	if (now>=d->expires) return false;
	if (revision==d->trial.desired.revision) {
		/* Retry only the exact pinned publication after operator inspection. */
		if (!inspected || !publication_current(d->dir,&d->trial.desired)) return false;
	} else if (!apply_publish(&d->trial,&d->snapshot)) return false;
	if (!apply_start(&d->trial,revision,d->l2 ? APPLY_L2 : APPLY_IP,now,inspected))
		return false;
	stop(d);
	memset(&d->expected,0,sizeof d->expected);
#ifdef WITH_ROUTED_APPLY
	d->transferred=false;
#endif
	return true;
}

static bool pending(struct delivery *d)
{
	struct apply *a=&d->trial;
	uint64_t now=milliseconds();
	apply_tick(a,now);
	if (a->status!=APPLY_PENDING) {
		stop(d);
		return false;
	}
	if (trial_path(d) && eligible(d,now) &&
	    publication_current(d->dir,&a->desired)) {
		now=milliseconds();
		apply_tick(a,now);
		if (now<d->expires && a->status==APPLY_PENDING) return true;
	}
	apply_interrupt(a);
	stop(d);
	return false;
}

#ifdef WITH_ROUTED_APPLY
void delivery_applied(struct delivery *d, int udp, const struct sockaddr_in *source,
                      const void *payload, bool transfer_ready)
{
	if (source->sin_addr.s_addr!=d->peer.s_addr ||
	    source->sin_port!=htons(RC_CLIENT_PORT) ||
	    memcmp(payload,&d->expected,sizeof d->expected)) return;
	/* APPLIED is sent once. Consume at most one transfer datagram already
	 * ready at this poll, then decide immediately even if the ACK is absent. */
	if (transfer_ready && d->service) delivery_step(d);
	if (!d->transferred || !pending(d) ||
	    !apply_response(&d->trial,d->trial.id,APPLY_IP,milliseconds()))
		return;
	struct rc_l2_get reply=d->expected;
	reply.control.p.kind=RC_CONFIRM;
	if (sendto(udp,&reply,sizeof reply,0,(const void *)source,sizeof *source)!=sizeof reply)
		delivery_send_failed(d);
}
#endif
#ifdef WITH_L2_APPLY
/* The transfer can close before the independent Apply deadline. Only
 * a complete sequence of DATA replies can precede APPLIED. */
static size_t confirm(struct delivery *d, const void *payload, union l2_reply *reply)
{
	struct rc_l2_get applied=d->expected;
	if (applied.block*RC_L2_BLOCK<d->snapshot.length) return 0;
	applied.block=0;
	applied.control.p.kind=RC_APPLIED;
	if (memcmp(payload,&applied,sizeof applied) ||
	    !apply_response(&d->trial,d->trial.id,APPLY_L2,milliseconds()))
		return 0;
	stop(d);
	reply->confirm=applied;
	reply->confirm.control.p.kind=RC_CONFIRM;
	return sizeof applied;
}
#endif
#endif

void delivery_step(struct delivery *d)
{
#ifdef WITH_APPLY
	if (!pending(d)) return;
#endif
	if (!d->deadline || !current(d,milliseconds()) || d->l2) return;
	struct pollfd slots[2];
	uint64_t now=milliseconds();
	int active=tftp_prepare(d->service,slots,now)>=0;
	/* Release the listener on completion, client error or retry exhaustion. */
	if (now>=d->expires || now>=d->deadline) {
		stop(d);
		return;
	}
	int result=tftp_step(d->service,now);
#ifdef WITH_ROUTED_APPLY
	d->transferred=result==1;
#endif
	if (result || (active && tftp_prepare(d->service,slots,now)<0)) stop(d);
}

/* rtlpgd checks both Ethernet addresses on its interface-bound socket.
 * Keep the last GET repeatable even when it requested the final block. */
size_t delivery_l2(struct delivery *d, const void *payload, size_t length,
                   union l2_reply *reply)
{
	static const uint8_t zero[RC_KEY];
#ifdef WITH_L2_APPLY
	if (!pending(d)) return 0;
#endif
	uint64_t now=milliseconds();
	if (!d->l2 || d->port || now>=d->expires) return 0;
	struct publication *pub=&d->snapshot;
	struct rc_l2_get *expected=&d->expected;
	if (length==sizeof(struct rc_query)) {
		struct rc_query q;
		memcpy(&q,payload,sizeof q);
		const struct rc_packet *p=&q.control.p;
		if (now<d->next_query || !RC_VALID(p) || p->kind!=REQUEST_KIND ||
		    memcmp(q.control.mac,d->mac,6) || memcmp(p->key,d->key,RC_KEY) ||
		    memcmp(p->reserved,zero,6) || memcmp(q.revision,zero,8)) return 0;
#ifdef WITH_L2_APPLY
		if (expected->control.p.kind || !valid_sequence(p)) return 0;
#endif
		/* One query per attempt. A duplicate cannot extend the window
		 * or switch the snapshot underneath outstanding GETs. */
		if (d->deadline && now<d->deadline &&
		    (expected->block*RC_L2_BLOCK<pub->length ||
		     !memcmp(p->seq,expected->control.p.seq,2))) return 0;
		d->next_query=now+1000;
		stop(d);
#ifndef WITH_L2_APPLY
		if (!eligible(d,now) || publication_load(d->dir,d->mac,d->key,1,pub)) return 0;
#endif
		if (memcmp(q.machine,pub->machine,RC_MACHINE_LEN) ||
		    memcmp(q.build,pub->build,RC_BUILD_LEN)) return 0;
		d->deadline=now+15000;
		if (!current(d,milliseconds())) return 0;
		reply->revision=offer(d,&q);
		*expected=(struct rc_l2_get){.control=reply->revision.offer.control};
		expected->control.p.kind=RC_L2_GET;
		memcpy(expected->revision,reply->revision.offer.revision,8);
		d->repeats=0;
		return sizeof reply->revision;
	}
#ifdef WITH_L2_APPLY
	if (length==sizeof *expected &&
	    ((const uint8_t *)payload)[offsetof(struct rc_l2_get,control.p.kind)]==RC_APPLIED)
		return confirm(d,payload,reply);
#endif
	if (length!=sizeof *expected || !d->deadline) return 0;
	struct rc_l2_get get;
	memcpy(&get,payload,sizeof get);
	if (memcmp(&get,expected,offsetof(struct rc_l2_get,block))) return 0;
	size_t offset=get.block*RC_L2_BLOCK;
	if (offset>=pub->length) return 0;
#ifdef WITH_L2_APPLY
	/* Confirmation can outlive the GET window. Never count a rejected
	 * final GET as progress, even after stop() closes the transfer. */
	if (!current(d,milliseconds())) return 0;
#endif
	if (get.block==expected->block) {
		expected->block++;
		d->repeats=2;
	} else if (get.block+1==expected->block && d->repeats) {
		d->repeats--;
	} else return 0;
#ifndef WITH_L2_APPLY
	if (!current(d,milliseconds())) return 0;
#endif
	size_t n=pub->length-offset;
	if (n>RC_L2_BLOCK) n=RC_L2_BLOCK;
	struct l2_block *data=&reply->data;
	data->header.header=get;
	data->header.header.control.p.kind=RC_L2_DATA;
	data->header.length[0]=n>>8;
	data->header.length[1]=n;
	memcpy(data->bytes,pub->data+offset,n);
	return sizeof data->header+n;
}
