/* Offline wire and publication tests. No sockets or interface required. */
#define _POSIX_C_SOURCE 200809L
#include "delivery.h"
#include "publish.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void put(int dir,const char *name,const void *data,size_t size)
{
	int fd=openat(dir,name,O_WRONLY|O_CREAT|O_TRUNC,0600);
	assert(fd>=0 && write(fd,data,size)==(ssize_t)size);
	assert(!close(fd));
}

int main(void)
{
	char path[]="build/l2-test-XXXXXX";
	assert(mkdtemp(path));
	int root=open(path,O_RDONLY|O_DIRECTORY);
	assert(root>=0 && !mkdirat(root,"device",0700));
	int dir=openat(root,"device",O_RDONLY|O_DIRECTORY);
	assert(dir>=0);
	struct rc_query q={
		.control={.mac={2,1,2,3,4,5},.p={.magic="RTLC",.version=RC_VERSION,
		          .kind=RC_QUERY,.seq={1,2},.key="0123456789abcdef0123456789abcdef"}},
		.machine="SWGT024_V2_0_UNMANAGED",.build="v1-l2"
	};
	uint8_t mac[6], key[RC_KEY];
	memcpy(mac,q.control.mac,6);
	memcpy(key,q.control.p.key,RC_KEY);
	put(dir,"passkey",key,RC_KEY);
	put(dir,"mode","l2",2);
	struct delivery d={.registry_path=path,.registry=root,.device="device",
	                   .dir=dir,.mac=mac,.key=key};
	union l2_reply out;
#define REQUEST(x) delivery_l2(&d,&(x),sizeof(x),&out)
#ifdef SIM_L2_RAM
	struct published file;
	uint8_t bytes[513]={0,'R','C','1',249,1};
	size_t n=publication_pack(&file,mac,key,1,1,(char *)q.machine,
	                          (char *)q.build,bytes,sizeof bytes);
	assert(n);
	put(dir,PUBLISHED,&file,n);
	d.l2=1;
	assert(!delivery_arm(&d));
	delivery_checkin(&d,(struct in_addr){0},NULL,0,UINT64_MAX);
	q.control.p.seq[0]=0;
	q.control.p.seq[1]=1;
	assert(!REQUEST(q));
	assert(delivery_arm(&d) && !delivery_arm(&d));
	q.control.p.seq[1]=2;
	assert(!REQUEST(q));
	q.control.p.seq[1]=1;
	assert(REQUEST(q)==sizeof(struct rc_revision));
	struct rc_l2_get get=d.expected, applied=get;
	applied.control.p.kind=RC_APPLIED;
	assert(!REQUEST(applied));
	assert(REQUEST(get)==sizeof(struct rc_l2_data)+512);
	assert(!REQUEST(applied));
	get.block++;
	struct delivery partial=d;
	d.deadline=1;
	assert(!REQUEST(get));
	assert(!REQUEST(applied) && d.expected.block==get.block);
	d=partial;
	assert(REQUEST(get)==sizeof(struct rc_l2_data)+1);
	for (size_t i=0;i<sizeof applied;i++) {
		struct rc_l2_get bad=applied;
		((uint8_t *)&bad)[i]^=1;
		assert(!REQUEST(bad));
	}
	assert(!delivery_l2(&d,&applied,sizeof applied-1,&out));
	/* Fork independent outcomes from the same completed transfer. */
	struct delivery ready=d;
	delivery_send_failed(&d);
	assert(!REQUEST(applied) && d.trial.status==APPLY_UNCERTAIN);
	d=ready;
	/* Same-second M1 traffic cannot earn an ACK. Only a valid REGISTER
	 * retires the previous heartbeat and trial. */
	struct rc_packet m1=q.control.p;
	m1.kind=RC_HEARTBEAT;
	assert(!delivery_m1_reply(&d,&m1,true));
	m1.kind=RC_REGISTER;
	m1.key[0]^=1;
	assert(!delivery_m1_reply(&d,&m1,true));
	m1.key[0]^=1;
	m1.reserved[0]=1;
	assert(!delivery_m1_reply(&d,&m1,true));
	m1.reserved[0]=0;
	m1.version++;
	assert(!delivery_m1_reply(&d,&m1,true));
	assert(d.expires && d.trial.status==APPLY_PENDING);
	m1.version=RC_VERSION;
	assert(!delivery_m1_reply(&d,&m1,true));
	assert(!d.expires && !d.deadline && d.trial.status==APPLY_UNCERTAIN);
	delivery_checkin(&d,(struct in_addr){0},NULL,0,UINT64_MAX);
	assert(!REQUEST(applied) && !delivery_arm(&d));
	d=ready;
	assert(delivery_m1_reply(&d,&m1,false) && !d.expires && !REQUEST(applied));
	d=ready;
	d.trial.path=APPLY_IP;
	assert(!REQUEST(applied));
	d=ready;
	d.trial.deadline_ms=0;
	assert(!REQUEST(applied) && d.trial.status==APPLY_EXPIRED);
	d=ready;
	d.expires=0;
	assert(!REQUEST(applied));
	delivery_checkin(&d,(struct in_addr){0},NULL,0,UINT64_MAX);
	assert(!REQUEST(applied) && !delivery_arm(&d));
	d=ready;
	d.deadline=1;
	delivery_step(&d);
	d.next_query=0;
	assert(!REQUEST(q));
	assert(REQUEST(applied)==sizeof applied);
	struct rc_l2_get confirm=applied;
	confirm.control.p.kind=RC_CONFIRM;
	assert(!memcmp(&out.confirm,&confirm,sizeof confirm));
	assert(!REQUEST(applied) && !REQUEST(get) && !delivery_arm(&d));
	assert(d.trial.status==APPLY_CONFIRMING && !d.trial.confirmed.revision);
	/* A short or failed CONFIRM send cannot establish settlement. */
	delivery_send_failed(&d);
	assert(d.trial.status==APPLY_UNCERTAIN && !d.trial.confirmed.revision);
	assert(!REQUEST(applied) && !delivery_arm(&d));
	d=ready;
	put(dir,"mode","udp",3);
	assert(!REQUEST(applied));
	put(dir,"mode","l2",2);
	d=ready;
	n=publication_pack(&file,mac,key,1,2,(char *)q.machine,
	                   (char *)q.build,bytes,sizeof bytes);
	assert(n);
	put(dir,PUBLISHED,&file,n);
	assert(!REQUEST(applied) && d.trial.status==APPLY_UNCERTAIN);
	d.trial=(struct apply){0};
	assert(!delivery_arm(&d));
#elif defined(MANAGED_APPLY)
	struct published file;
	uint8_t bytes[9]={0,'R','C','1',1};
	uint64_t revision=UINT64_C(0x8000000000000001);
	size_t n=publication_pack(&file,mac,key,1,revision,(char *)q.machine,
	                          (char *)q.build,bytes,sizeof bytes);
	assert(n);
	put(dir,PUBLISHED,&file,n);
	d.l2=1;
	assert(!delivery_arm_revision(&d,revision,false));
	delivery_checkin(&d,(struct in_addr){0},NULL,0,UINT64_MAX);
	assert(!delivery_arm_revision(&d,1,false));
	assert(delivery_arm_revision(&d,revision,false));
	assert(!REQUEST(q)); /* ordinary receipt cannot consume the arm */
	q.control.p.kind=RC_DEPLOY_QUERY;
	assert(REQUEST(q)==sizeof(struct rc_revision));
	assert(!delivery_arm_revision(&d,revision,true));
	struct rc_l2_get get=d.expected;
	assert(REQUEST(get)==sizeof(struct rc_l2_data)+sizeof bytes);
	struct rc_l2_get applied=get;
	applied.control.p.kind=RC_APPLIED;
	assert(REQUEST(applied)==sizeof applied && out.confirm.control.p.kind==RC_CONFIRM);
	assert(!REQUEST(applied));
	d.trial.deadline_ms=0; /* no settlement proof */
	assert(!delivery_arm_revision(&d,revision,false));
	assert(d.trial.status==APPLY_UNCERTAIN);
	assert(delivery_arm_revision(&d,revision,true));
	assert(!REQUEST(applied));
	d.next_query=0;
	q.control.p.seq[1]++;
	assert(REQUEST(q)==sizeof(struct rc_revision));
	get=d.expected;
	assert(REQUEST(get)==sizeof(struct rc_l2_data)+sizeof bytes);
	assert(!REQUEST(applied));
	applied.control.p.seq[1]++;
	assert(REQUEST(applied)==sizeof applied && d.trial.id==2);
#else
	const unsigned sizes[]={513,4096};
	for (unsigned test=0;test<2;test++) {
		unsigned size=sizes[test];
		/* Synthetic payload for transport boundary tests only. */
		uint8_t bytes[4096]={0,'R','C','1',size-8,(size-8)>>8};
		for (unsigned i=8;i<size;i++) bytes[i]=i;
		struct published file;
		size_t n=publication_pack(&file,mac,key,1,0x8000000000000001ULL,
		                          (char *)q.machine,(char *)q.build,bytes,size);
		assert(n && n==HEADER_SIZE+size);
		put(dir,PUBLISHED,&file,n);
		assert(publication_load(dir,mac,key,0,&d.snapshot)<0);
		d.l2=0;
		d.expires=UINT64_MAX;
		assert(!REQUEST(q));
		d.l2=1;
		d.expires=0;
		assert(!REQUEST(q));
		delivery_checkin(&d,(struct in_addr){0},NULL,0,UINT64_MAX);
		for (size_t i=0;i<sizeof q;i++) {
			size_t seq=offsetof(struct rc_query,control.p.seq);
			if (i==seq || i==seq+1) continue;
			struct rc_query bad=q;
			((uint8_t *)&bad)[i]^=1;
			d.next_query=0;
			assert(!REQUEST(bad));
		}
		d.next_query=0;
		assert(REQUEST(q)==sizeof(struct rc_revision));
		struct rc_revision rev=out.revision;
		assert(rev.offer.control.p.kind==RC_REVISION &&
		       !memcmp(rev.offer.control.p.key,(uint8_t[RC_KEY]){0},RC_KEY) &&
		       !memcmp(rev.offer.revision,file.revision,8) &&
		       !memcmp(rev.digest,d.snapshot.digest,32) &&
		       !rev.port[0] && !rev.port[1] && rev.length[0]*256u+rev.length[1]==size);
		struct rc_l2_get get=d.expected;
		assert(get.control.p.kind==RC_L2_GET && !get.block);
		for (size_t i=0;i<sizeof get;i++) {
			struct rc_l2_get bad=get;
			((uint8_t *)&bad)[i]^=1;
			assert(!REQUEST(bad));
		}
		for (unsigned pos=0;pos<size;pos+=512,get.block++) {
			unsigned len=size-pos>512 ? 512 : size-pos;
			for (int attempt=0;attempt<3;attempt++) {
				assert(REQUEST(get)==sizeof(struct rc_l2_data)+len);
				struct rc_l2_data *h=&out.data.header;
				assert(h->header.control.p.kind==RC_L2_DATA);
				h->header.control.p.kind=RC_L2_GET;
				assert(!memcmp(&h->header,&get,sizeof get));
				assert(h->length[0]*256u+h->length[1]==len);
				assert(!memcmp(out.data.bytes,bytes+pos,len));
			}
			assert(!REQUEST(get));
		}
		assert(!REQUEST(get));
		d.next_query=0;
		assert(!REQUEST(q));
		q.control.p.seq[1]++;
		assert(REQUEST(q));
		get.block=0;
		get.control.p.seq[1]++;
		if (size==4096) {
			put(dir,"mode","udp",3);
			assert(!REQUEST(get) && !d.deadline && !d.expires);
			break;
		}
		d.expires=1;
		assert(!REQUEST(get));
		delivery_step(&d);
		assert(!d.deadline);
		delivery_checkin(&d,(struct in_addr){0},NULL,0,UINT64_MAX);
		d.next_query=0;
		assert(REQUEST(q));
		d.deadline=1;
		assert(!REQUEST(get) && !d.deadline);
		d.next_query=0;
		assert(REQUEST(q));
		assert(!unlinkat(dir,PUBLISHED,0));
		assert(!REQUEST(get) && !d.deadline);
	}
#endif
	assert(!unlinkat(dir,PUBLISHED,0) && !unlinkat(dir,"mode",0) &&
	       !unlinkat(dir,"passkey",0) && !close(dir));
	assert(!unlinkat(root,"device",AT_REMOVEDIR) && !close(root) && !rmdir(path));
	puts("Offline Ethernet receipt passed");
}
