/* Offline M3EY. Exercise the real delivery and TFTP loops with scripted I/O. */
#define _POSIX_C_SOURCE 200809L
#include "delivery.h"
#include "publish.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct sockaddr_in source, client;
static int input=-1, fail;
static const void *packet;
static size_t length;
static struct rc_l2_get confirmed;
static unsigned confirms;

int __wrap_socket(int family, int type, int protocol)
{
	assert(family==AF_INET && (type & SOCK_DGRAM) && !protocol);
	return open("/dev/null",O_RDONLY);
}

int __wrap_setsockopt(int fd, int level, int opt, const void *v, socklen_t n)
{
	assert(fd>=0 && level==SOL_SOCKET && opt && v && n);
	return 0;
}

int __wrap_bind(int fd, const struct sockaddr *addr, socklen_t n)
{
	assert(fd>=0 && addr && n==sizeof source);
	return 0;
}

ssize_t __wrap_recvfrom(int fd, void *buf, size_t n, int flags,
                        struct sockaddr *addr, socklen_t *size)
{
	assert(flags==MSG_TRUNC && *size==sizeof client);
	if (fd!=input) {
		errno=EAGAIN;
		return -1;
	}
	input=-1;
	assert(length<=n);
	memcpy(addr,&client,sizeof client);
	memcpy(buf,packet,length);
	return length;
}

ssize_t __wrap_sendto(int fd, const void *buf, size_t n, int flags,
                      const struct sockaddr *addr, socklen_t size)
{
	assert(!flags && size==sizeof source);
	if (fail) {
		errno=EAGAIN;
		return -1;
	}
	if (fd==-1) {
		assert(!memcmp(addr,&source,sizeof source));
		if (n==sizeof confirmed) {
			memcpy(&confirmed,buf,n);
			confirms++;
		} else assert(n==sizeof(struct rc_revision));
	}
	return n;
}

static void queue_packet(struct delivery *d, int slot, const void *data, size_t size)
{
	struct pollfd fds[2];
	delivery_prepare(d,fds);
	input=fds[slot].fd;
	assert(input>=0);
	packet=data;
	length=size;
}

static void feed(struct delivery *d, int slot, const void *data, size_t size)
{
	queue_packet(d,slot,data,size);
	delivery_step(d);
	assert(input==-1);
}

static void put(int dir, const char *name, const void *data, size_t n)
{
	int fd=openat(dir,name,O_WRONLY|O_CREAT|O_TRUNC,0600);
	assert(fd>=0 && write(fd,data,n)==(ssize_t)n && !close(fd));
}

int main(void)
{
	char path[]="build/routed-ram-XXXXXX";
	assert(mkdtemp(path));
	int root=open(path,O_RDONLY|O_DIRECTORY);
	assert(root>=0 && !mkdirat(root,"device",0700));
	int dir=openat(root,"device",O_RDONLY|O_DIRECTORY);
	assert(dir>=0);
	struct rc_query q={
		.control={.mac={2,1,2,3,4,5},.p={.magic="RTLC",.version=RC_VERSION,
		          .kind=RC_QUERY,.seq={0,1},.key="0123456789abcdef0123456789abcdef"}},
		.machine="SWGT024_V2_0_UNMANAGED",.build="v1-routed"
	};
	struct delivery d={.iface="mock",.port=1069,.local={htonl(0xc0000201)},
		.registry_path=path,.registry=root,.device="device",.dir=dir,
		.mac=q.control.mac,.key=q.control.p.key};
	source=(struct sockaddr_in){.sin_family=AF_INET,.sin_port=htons(RC_CLIENT_PORT),
		.sin_addr={htonl(0xc0000202)}};
	client=source;
	client.sin_port=htons(1234);
	uint8_t zero[6]={0}, bytes[512]={0,'R','C','1',248,1};
	struct published file;
	size_t n=publication_pack(&file,d.mac,d.key,0,1,(char *)q.machine,
	                          (char *)q.build,bytes,sizeof bytes);
	assert(n);
	put(dir,"passkey",d.key,RC_KEY);
	put(dir,"mode","static",6);
	put(dir,PUBLISHED,&file,n);
	assert(!delivery_arm(&d));
	delivery_checkin(&d,source.sin_addr,zero,1,UINT64_MAX);
	delivery_query(&d,-1,&source,&q);
	assert(!d.service && delivery_arm(&d) && !delivery_arm(&d));
	struct delivery armed=d;
	for (size_t i=0;i<sizeof q;i++) {
		struct rc_query bad=q;
		((uint8_t *)&bad)[i]^=1;
		delivery_query(&d,-1,&source,&bad);
		assert(!d.service);
		d=armed;
	}
	struct rc_l2_get applied={.control=q.control,.revision={[7]=1}};
	memset(applied.control.p.key,0,RC_KEY);
	applied.control.p.kind=SIM_APPLIED;
#define REPORT() delivery_applied(&d,-1,&source,&applied,false)
	static const char rrq[]="\0\1config.bin\0octet";
	enum { CANCEL, EXHAUST, UNSENT, SUCCESS };
	for (int scenario=CANCEL;scenario<=SUCCESS;scenario++) {
		d=armed;
		delivery_query(&d,-1,&source,&q);
		assert(d.service);
		fail=scenario==UNSENT;
		feed(&d,0,rrq,sizeof rrq);
		fail=0;
		if (scenario==EXHAUST) {
			for (int i=0;i<5;i++) feed(&d,0,rrq,sizeof rrq);
		} else if (scenario==CANCEL) {
			feed(&d,1,"\0\5\0\1",5);
		} else {
			feed(&d,1,"\0\4\0\1",4);
			/* Exact multiple needs the empty DATA and its own ACK. */
			REPORT();
			client.sin_port++;
			feed(&d,1,"\0\4\0\2",4);
			client.sin_port--;
			assert(d.service && !d.transferred && !confirms);
			feed(&d,1,"\0\4\0\2",4);
			if (scenario==UNSENT) {
				assert(d.service && !d.transferred);
				d.deadline=1;
				delivery_step(&d);
			}
		}
		assert(!d.service);
		if (scenario!=SUCCESS) {
			REPORT();
			assert(!confirms && !d.transferred);
		}
	}
	assert(d.transferred);
	struct delivery ready=d;
	d.next_query=0;
	delivery_query(&d,-1,&source,&q);
	assert(!d.service);
	for (size_t i=0;i<sizeof applied;i++) {
		struct rc_l2_get bad=applied;
		((uint8_t *)&bad)[i]^=1;
		delivery_applied(&d,-1,&source,&bad,false);
	}
	source.sin_port++;
	REPORT();
	source.sin_port--;
	source.sin_addr.s_addr++;
	REPORT();
	source.sin_addr.s_addr--;
	assert(!confirms && d.trial.status==APPLY_PENDING);
	struct rc_packet reg=q.control.p;
	reg.kind=RC_REGISTER;
	reg.reserved[0]=1;
	assert(!delivery_m1_reply(&d,&reg,true) && d.expires);
	reg.reserved[0]=0;
	assert(!delivery_m1_reply(&d,&reg,true) && !d.expires);
	delivery_checkin(&d,source.sin_addr,zero,1,UINT64_MAX);
	REPORT();
	assert(d.trial.status==APPLY_UNCERTAIN && !confirms);
	d=ready;
	delivery_checkin(&d,(struct in_addr){htonl(0xc0000203)},zero,1,UINT64_MAX);
	delivery_checkin(&d,source.sin_addr,zero,1,UINT64_MAX);
	REPORT();
	assert(d.trial.status==APPLY_UNCERTAIN && !confirms);
	d=ready;
	d.expires=1;
	REPORT();
	assert(d.trial.status==APPLY_UNCERTAIN && !confirms);
	d=ready;
	d.trial.deadline_ms=1;
	REPORT();
	assert(d.trial.status==APPLY_EXPIRED && !confirms);
	d=ready;
	fail=1;
	REPORT();
	fail=0;
	assert(d.trial.status==APPLY_UNCERTAIN && !confirms);
	d=ready;
	REPORT();
	REPORT();
	applied.control.p.kind=SIM_CONFIRM;
	assert(confirms==1 && !memcmp(&confirmed,&applied,sizeof applied));
	assert(d.trial.status==APPLY_CONFIRMING && !d.trial.confirmed.revision);
	applied.control.p.kind=SIM_APPLIED;
	/* Two sockets may wake together. Only a current final ACK can qualify
	 * this very APPLIED. A later ACK must never revive an early report. */
	enum { EARLY, ERROR_PACKET, OFFER_EXPIRED, TRIAL_EXPIRED, RECONNECT, FINAL_ACK };
	for (int scenario=EARLY;scenario<=FINAL_ACK;scenario++) {
		d=armed;
		delivery_query(&d,-1,&source,&q);
		feed(&d,0,rrq,sizeof rrq);
		feed(&d,1,"\0\4\0\1",4);
		if (scenario==ERROR_PACKET) queue_packet(&d,1,"\0\5\0\1",5);
		else queue_packet(&d,1,"\0\4\0\2",4);
		if (scenario==OFFER_EXPIRED) d.deadline=1;
		if (scenario==TRIAL_EXPIRED) d.trial.deadline_ms=1;
		if (scenario==RECONNECT) {
			assert(!delivery_m1_reply(&d,&reg,true));
			assert(d.trial.status==APPLY_UNCERTAIN);
		}
		delivery_applied(&d,-1,&source,&applied,scenario!=EARLY);
		if (scenario==EARLY) {
			assert(input>=0 && !d.transferred);
			delivery_step(&d);
			assert(d.transferred && d.trial.status==APPLY_PENDING);
		} else if (scenario==FINAL_ACK) {
			assert(input==-1 && d.transferred && d.trial.status==APPLY_CONFIRMING);
			REPORT();
		} else {
			assert(!d.transferred);
			assert((input==-1)==(scenario==ERROR_PACKET));
			input=-1; /* Invalidation closed the socket without reading. */
		}
		assert(!d.service && confirms==(scenario==FINAL_ACK ? 2u : 1u));
	}
	d=ready;
	assert(publication_pack(&file,d.mac,d.key,0,2,(char *)q.machine,
	                        (char *)q.build,bytes,sizeof bytes)==n);
	put(dir,PUBLISHED,&file,n);
	REPORT();
	assert(confirms==2 && d.trial.status==APPLY_UNCERTAIN);
	assert(!unlinkat(dir,PUBLISHED,0) && !unlinkat(dir,"mode",0) &&
	       !unlinkat(dir,"passkey",0) && !close(dir));
	assert(!unlinkat(root,"device",AT_REMOVEDIR) && !close(root) && !rmdir(path));
	puts("Offline routed RAM trial passed");
}
