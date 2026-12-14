/* rtlpgd M1. One explicitly enrolled peer on an isolated Ethernet segment. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>
#include <net/if.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../shared/controller.h"

struct frame {
	uint8_t dst[6], src[6], type[2];
	struct rc_packet p;
};
_Static_assert(sizeof(struct frame) == 60, "untagged Ethernet");
static const uint8_t broadcast[6] = {255,255,255,255,255,255};

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static int directory(const char *path)
{
	if (mkdir(path,0700) && errno != EEXIST) die(path);
	int fd = open(path, O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
	struct stat st;
	if (fd < 0 || fstat(fd,&st)) die(path);
	if (st.st_uid != geteuid() || (st.st_mode & 077)) {
		fprintf(stderr, "%s must be private and owned by the service user\n",path);
		exit(1);
	}
	return fd;
}

static void replace(int dir, const char *name, const void *data, size_t len, int durable)
{
	const char *tmp = ".next";
	int f = openat(dir,tmp,O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW,0600);
	if (f < 0 || write(f,data,len)!=(ssize_t)len || (durable && fsync(f)) ||
	    close(f) || renameat(dir,tmp,dir,name) || (durable && fsync(dir))) die(name);
}

static int read_key(int dir, const char *name, uint8_t *out)
{
	int f = openat(dir,name,O_RDONLY|O_NOFOLLOW);
	if (f < 0 && errno==ENOENT) return 0;
	struct stat st;
	if (f<0 || fstat(f,&st) || st.st_size!=RC_KEY || !S_ISREG(st.st_mode) ||
	    (st.st_mode & 077) || read(f,out,RC_KEY)!=RC_KEY || close(f)) die(name);
	return 1;
}

static void new_key(uint8_t *out)
{
	uint8_t random[RC_KEY/2];
	const char *hex = "0123456789abcdef";
	if (getrandom(random,sizeof random,0)!=sizeof random) die("getrandom");
	for (unsigned i=0;i<sizeof random;i++) {
		out[2*i]=hex[random[i]>>4];
		out[2*i+1]=hex[random[i]&15];
	}
}

static long long now(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC,&t)) die("clock");
	return t.tv_sec;
}

int main(int argc,char **argv)
{
	uint8_t peer[6], key[RC_KEY], self[6];
	char extra;
	if (argc!=5 || strlen(argv[1])>=IFNAMSIZ || strlen(argv[2])!=17 ||
	    sscanf(argv[2],"%2hhx:%2hhx:%2hhx:%2hhx:%2hhx:%2hhx%c",
	           peer,peer+1,peer+2,peer+3,peer+4,peer+5,&extra)!=6 ||
	    (peer[0]&1) || !memcmp(peer,(uint8_t[6]){0},6)) {
		fprintf(stderr,"usage: rtlpgd INTERFACE SWITCH-MAC PRIVATE-DIR RUNTIME-DIR\n");
		return 2;
	}
	umask(077);
	setvbuf(stdout,NULL,_IOLBF,0);
	int registry=directory(argv[3]), run=directory(argv[4]);
	if (flock(registry,LOCK_EX|LOCK_NB)) die("registry in use");
	char id[13];
	for (int i=0;i<6;i++) snprintf(id+i*2,3,"%02x",peer[i]);
	if (mkdirat(registry,id,0700) && errno!=EEXIST) die(id);
	int dir=openat(registry,id,O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
	if (dir<0) die(id);
	int owned=read_key(dir,"passkey",key);
	int pending=!owned && read_key(dir,"pending",key);
	int s=socket(AF_PACKET,SOCK_RAW,htons(RC_TYPE));
	struct ifreq req={0};
	strcpy(req.ifr_name,argv[1]);
	if (s<0 || ioctl(s,SIOCGIFHWADDR,&req)) die("Ethernet socket");
	memcpy(self,req.ifr_hwaddr.sa_data,6);
	struct sockaddr_ll addr={.sll_family=AF_PACKET,.sll_protocol=htons(RC_TYPE),
		.sll_ifindex=(int)if_nametoindex(argv[1]),.sll_halen=6};
	if (!addr.sll_ifindex || bind(s,(void*)&addr,sizeof addr)) die("bind");
	memcpy(addr.sll_addr,peer,6);
	struct pollfd poller={.fd=s,.events=POLLIN};
	long long seen=0, last_send=-1;
	unsigned count=0;
	int dirty=1, online=0;
	printf("listening %s for %s\n",argv[1],id);
	for (;;) {
		if (online && now()-seen>=75) { online=0; dirty=1; }
		if (dirty) {
			char status[192];
			const char *state=online?"online":owned?"offline":pending?"pending":"waiting";
			int n=snprintf(status,sizeof status,"mac=%s\nstate=%s\ncheckins=%u\nlast_seen_monotonic=%lld\n",id,state,count,seen);
			replace(run,id,status,(size_t)n,0);
			printf("%s %s checkins=%u\n",id,state,count);
			dirty=0;
		}
		int r=poll(&poller,1,1000);
		if (r<0 && errno==EINTR) continue;
		if (r<0 || (poller.revents & (POLLERR|POLLHUP|POLLNVAL))) die("poll");
		if (!r) continue;
		struct frame f;
		ssize_t n=recv(s,&f,sizeof f,MSG_TRUNC);
		if (n<0 && errno!=EINTR) die("recv");
		if (n!=sizeof f || memcmp(peer,f.src,6) || !RC_VALID(&f.p) ||
		    f.type[0]!=(RC_TYPE>>8) || f.type[1]!=(uint8_t)RC_TYPE || now()==last_send) continue;
		struct frame reply={.type={RC_TYPE>>8,(uint8_t)RC_TYPE},
			.p={.magic={'R','T','L','C'},.version=RC_VERSION}};
		memcpy(reply.src,self,6);
		memcpy(reply.dst,peer,6);
		memcpy(reply.p.seq,f.p.seq,2);
		if (f.p.kind==RC_DISCOVER && !owned && !memcmp(f.dst,broadcast,6)) {
			if (!pending) {
				new_key(key);
				replace(dir,"pending",key,RC_KEY,1);
				pending=dirty=1;
			}
			reply.p.kind=RC_OFFER;
			memcpy(reply.p.key,key,RC_KEY);
		} else if ((f.p.kind==RC_REGISTER || f.p.kind==RC_HEARTBEAT) && !memcmp(f.dst,self,6)
		           && (owned || (pending && f.p.kind==RC_REGISTER)) && !memcmp(key,f.p.key,RC_KEY)) {
			if (!owned) {
				if (renameat(dir,"pending",dir,"passkey") || fsync(dir)) die("register");
				owned=1;
				pending=0;
			}
			online=dirty=1;
			seen=now();
			count++;
			reply.p.kind=RC_ACK;
		} else continue;
		if (sendto(s,&reply,sizeof reply,0,(void*)&addr,sizeof addr)<0) perror("sendto");
		else last_send=now();
	}
}
