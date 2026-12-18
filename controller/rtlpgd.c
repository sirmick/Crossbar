/* rtlpgd. One explicitly enrolled peer on an isolated management network. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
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
#include "delivery.h"

struct frame {
	uint8_t dst[6], src[6], type[2];
	struct rc_packet p;
};
_Static_assert(sizeof(struct frame) == 60, "untagged Ethernet");
struct config_frame {
	uint8_t dst[6], src[6], type[2];
	union l2_reply payload;
};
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
	if (unlinkat(dir,tmp,0) && errno!=ENOENT) die(tmp);
	int f = openat(dir,tmp,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
	if (f < 0 || write(f,data,len)!=(ssize_t)len || (durable && fsync(f)) ||
	    close(f) || renameat(dir,tmp,dir,name) || (durable && fsync(dir))) die(name);
}

static int read_private(int dir, const char *name, uint8_t *out, size_t len)
{
	int f = openat(dir,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
	if (f < 0 && errno==ENOENT) return 0;
	struct stat st;
	if (f<0 || fstat(f,&st)) die(name);
	if (!S_ISREG(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode & 077) ||
	    st.st_size!=(off_t)len || read(f,out,len)!=(ssize_t)len) {
		fprintf(stderr,"invalid private file: %s\n",name);
		exit(1);
	}
	if (close(f)) die(name);
	return 1;
}

static int read_key(int dir, const char *name, uint8_t *out)
{
	if (!read_private(dir,name,out,RC_KEY)) return 0;
	for (int i=0;i<RC_KEY;i++) {
		if ((out[i]<'0' || out[i]>'9') && (out[i]<'a' || out[i]>'f')) {
			fprintf(stderr,"invalid token: %s\n",name);
			exit(1);
		}
	}
	return 1;
}

enum enrollment { UNBOUND, L2, UDP, STATIC_UDP };

static enum enrollment read_mode(int dir)
{
	struct stat st;
	if (fstatat(dir,"mode",&st,AT_SYMLINK_NOFOLLOW)) {
		if (errno==ENOENT) return UNBOUND;
		die("mode");
	}
	uint8_t data[6];
	if (st.st_size>0 && st.st_size<=6 && read_private(dir,"mode",data,st.st_size)) {
		if (st.st_size==2 && !memcmp(data,"l2",2)) return L2;
		if (st.st_size==3 && !memcmp(data,"udp",3)) return UDP;
		if (st.st_size==6 && !memcmp(data,"static",6)) return STATIC_UDP;
	}
	fprintf(stderr,"invalid enrollment mode\n");
	exit(1);
}

static void controller_id(int registry, uint8_t *id, int required)
{
	if (!read_private(registry,"controller-id",id,6)) {
		if (required) {
			fprintf(stderr,"missing controller-id for UDP binding\n");
			exit(1);
		}
		if (getrandom(id,6,0)!=6) die("getrandom");
		id[0]=(id[0]&0xfc)|2;
		replace(registry,"controller-id",id,6,1);
	} else if ((id[0]&3)!=2) {
		fprintf(stderr,"invalid controller-id\n");
		exit(1);
	}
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

static int unicast(struct in_addr ip)
{
	unsigned first=ntohl(ip.s_addr)>>24;
	return first && first!=127 && first<224;
}

/* Retain the interface snapshot only for opt-in delivery. */
static struct ifaddrs *addresses;

static int suitable(const char *iface, struct in_addr peer)
{
	for (struct ifaddrs *a=addresses;a;a=a->ifa_next) {
		if (!a->ifa_addr || a->ifa_addr->sa_family!=AF_INET ||
		    strcmp(a->ifa_name,iface)) continue;
		uint32_t ip=((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr;
		if (ip==peer.s_addr) return 0;
		if ((a->ifa_flags & IFF_BROADCAST) && a->ifa_broadaddr &&
		    ((struct sockaddr_in *)a->ifa_broadaddr)->sin_addr.s_addr==peer.s_addr)
			return 0;
		if (!a->ifa_netmask) continue;
		uint32_t mask=((struct sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr;
		if (ntohl(~mask)>1 &&
		    (peer.s_addr==(ip | ~mask) || peer.s_addr==(ip & mask))) return 0;
	}
	return 1;
}

static int udp_socket(const char *iface, const char *address, struct delivery *d)
{
	struct sockaddr_in local={.sin_family=AF_INET,.sin_port=htons(RC_PORT)};
	if (inet_pton(AF_INET,address,&local.sin_addr)!=1 || !unicast(local.sin_addr)) {
		fprintf(stderr,"expected a unicast IPv4 address\n");
		exit(2);
	}
	struct ifaddrs *list;
	if (getifaddrs(&list)) die("getifaddrs");
	int found=0;
	for (struct ifaddrs *a=list;a;a=a->ifa_next) {
		if (a->ifa_addr && a->ifa_addr->sa_family==AF_INET && !strcmp(a->ifa_name,iface) &&
		    ((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr==local.sin_addr.s_addr)
			found=1;
	}
	if (d->port) {
		addresses=list;
		d->local=local.sin_addr;
	} else freeifaddrs(list);
	if (!found) {
		fprintf(stderr,"IPv4 address missing on selected interface\n");
		exit(2);
	}
	int s=socket(AF_INET,SOCK_DGRAM,0);
	if (s<0 || setsockopt(s,SOL_SOCKET,SO_BINDTODEVICE,iface,strlen(iface)+1) ||
	    bind(s,(void*)&local,sizeof local)) die("UDP bind");
	return s;
}

static const uint8_t zero[RC_KEY];

int main(int argc,char **argv)
{
	uint8_t peer[6], key[RC_KEY], self[6];
	char extra;
	if ((argc<5 || argc>7) || !argv[1][0] || strlen(argv[1])>=IFNAMSIZ || strlen(argv[2])!=17 ||
	    sscanf(argv[2],"%2hhx:%2hhx:%2hhx:%2hhx:%2hhx:%2hhx%c",
	           peer,peer+1,peer+2,peer+3,peer+4,peer+5,&extra)!=6 ||
	    (peer[0]&1) || !memcmp(peer,(uint8_t[6]){0},6)) {
		fprintf(stderr,"usage: rtlpgd INTERFACE SWITCH-MAC PRIVATE-DIR RUNTIME-DIR [--l2-config | BIND-IPV4 [TFTP-PORT]]\n");
		return 2;
	}
	int l2=argc>=6 && !strcmp(argv[5],"--l2-config");
	if (l2 && argc!=6) return 2;
#ifdef MANAGED_APPLY
	if (!l2 && argc!=7) return 2;
#elif defined(WITH_L2_APPLY)
	if (!l2) return 2;
#elif defined(WITH_ROUTED_APPLY)
	if (argc!=7) return 2;
#endif
	unsigned long port=0;
	if (argc==7) {
		port=strtoul(argv[6],NULL,10);
		if (strspn(argv[6],"0123456789")!=strlen(argv[6]) ||
		    port<1024 || port>65535 || port==RC_PORT || port==RC_CLIENT_PORT) {
			fprintf(stderr,"invalid TFTP port\n");
			return 2;
		}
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
	struct stat st;
	if (fstat(dir,&st)) die(id);
	if (st.st_uid!=geteuid() || (st.st_mode & 077)) {
		fprintf(stderr,"invalid private switch directory\n");
		return 1;
	}
	int owned=read_key(dir,"passkey",key);
	int pending=read_key(dir,"pending",key);
	enum enrollment mode=read_mode(dir);
	/* The obsolete marker didn't distinguish Ethernet from UDP. */
	int obsolete=fstatat(dir,"discovered",&st,AT_SYMLINK_NOFOLLOW)==0;
	if (!obsolete && errno!=ENOENT) die("discovered");
	/* A pending key with l2/udp mode is a registration interrupted
	 * between the durable mode write and the passkey rename. */
	if ((owned && pending) || (mode==STATIC_UDP && !owned) ||
	    (mode!=UNBOUND && !owned && !pending) || obsolete) {
		fprintf(stderr,"inconsistent enrollment state\n");
		return 1;
	}
	if (l2 && (mode==UDP || mode==STATIC_UDP || (owned && mode!=L2))) {
		fprintf(stderr,"expected explicit L2 enrollment or new registry\n");
		return 1;
	}
#ifdef WITH_ROUTED_APPLY
	if (!l2 && mode!=STATIC_UDP) return 2;
#endif
	if (owned && mode==UNBOUND) mode=L2; /* Existing M1 registry. */
	uint8_t controller[6]={0};
	int udp=-1;
	struct delivery delivery={.iface=argv[1],.registry_path=argv[3],.device=id,
		.registry=registry,.dir=dir,.port=port,.l2=l2,.mac=peer,.key=key};
	if (argc>=6 && !l2) {
		udp=udp_socket(argv[1],argv[5],&delivery);
		controller_id(registry,controller,mode==UDP);
	}
	int s=socket(AF_PACKET,SOCK_RAW,0);
	struct ifreq req={0};
	strcpy(req.ifr_name,argv[1]);
	if (s<0 || ioctl(s,SIOCGIFHWADDR,&req)) die("Ethernet socket");
	memcpy(self,req.ifr_hwaddr.sa_data,6);
	struct sockaddr_ll addr={.sll_family=AF_PACKET,.sll_protocol=htons(RC_TYPE),
		.sll_ifindex=(int)if_nametoindex(argv[1]),.sll_halen=6};
	if (!addr.sll_ifindex || bind(s,(void*)&addr,sizeof addr)) die("bind");
	memcpy(addr.sll_addr,peer,6);
	struct pollfd poller[]={
		{.fd=s,.events=POLLIN},{.fd=udp,.events=POLLIN},
		{.fd=-1},{.fd=-1}, /* TFTP */
#ifdef WITH_APPLY
		{.fd=STDIN_FILENO,.events=POLLIN},
#endif
	};
#ifdef WITH_APPLY
	/* Consume one bounded line without blocking on a partial command. */
#ifdef MANAGED_APPLY
	char command[40];
#else
	char command[sizeof "apply 1"];
#endif
	size_t used=0;
#endif
	long long seen=0, last_send[2]={-1,-1};
	unsigned count=0;
	int dirty=1, online=0, routed=0;
	printf("listening %s for %s\n",argv[1],id);
	/* Process control first, including a possible peer change. Every
	 * continue then services the transport with fresh eligibility. */
	for (;;delivery_step(&delivery)) {
		if (online && now()-seen>=75) { online=0; dirty=1; }
		if (dirty) {
			char status[192];
			const char *state=online?"online":owned?"offline":pending?"pending":"waiting";
			int n=snprintf(status,sizeof status,"mac=%s\nstate=%s\ncheckins=%u\nlast_seen_monotonic=%lld\n",id,state,count,seen);
			replace(run,id,status,(size_t)n,0);
			printf("%s %s checkins=%u\n",id,state,count);
			dirty=0;
		}
		int timeout=delivery_prepare(&delivery,poller+2);
		int r=poll(poller,sizeof poller/sizeof *poller,timeout);
		if (r<0 && errno==EINTR) continue;
		if (r<0 || (poller[0].revents & (POLLERR|POLLHUP|POLLNVAL))) die("poll");
#ifdef WITH_APPLY
		if (poller[4].revents) {
#ifdef MANAGED_APPLY
			char c;
			ssize_t n=read(STDIN_FILENO,&c,1);
			if (n<=0) {
				if (!n || (errno!=EINTR && errno!=EAGAIN)) poller[4].fd=-1;
			} else if (c!='\n') {
				if (used<sizeof command) command[used++]=c;
			} else {
				/* One complete decimal revision. Discard long and binary lines. */
				bool inspected=used>=6 && !memcmp(command,"retry ",6);
				bool valid=used>6 && used<sizeof command &&
				           (inspected || !memcmp(command,"apply ",6)) && command[6]!='0';
				uint64_t rev=0;
				for (size_t j=6;valid && j<used;j++) {
					unsigned digit=command[j]-'0';
					if (digit>9 || rev>(UINT64_MAX-digit)/10) valid=false;
					else rev=rev*10+digit;
				}
				if (valid && delivery_arm_revision(&delivery,rev,inspected))
					printf("armed %llu\n",(unsigned long long)rev);
				else puts("refused");
				used=0;
			}
#else
			ssize_t n=read(STDIN_FILENO,command+used,sizeof command-used);
			if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
			if (n>0) used+=(size_t)n;
			if (n<=0 || used==sizeof command || memchr(command,'\n',used)) {
				poller[4].fd=-1;
				if (used==sizeof command && !memcmp(command,"apply 1\n",used) &&
				    delivery_arm(&delivery)) {
					puts("armed 1");
					fflush(stdout);
				}
			}
#endif
		}
#endif
		if (!poller[0].revents && !poller[1].revents) continue;
		/* Alternate when both sockets are busy. A lost UDP reply can
		 * produce an asynchronous ICMP error on the next receive. */
		routed=poller[1].revents && (!poller[0].revents || !routed);
		struct sockaddr_in source;
		socklen_t len=sizeof source;
		struct frame f;
		struct rc_query query;
		struct rc_datagram *datagram=&query.control;
		struct rc_packet *p;
		if (routed) {
			ssize_t n=recvfrom(udp,&query,sizeof query,MSG_TRUNC,
			                   (void*)&source,&len);
			if (n!=sizeof *datagram && n!=sizeof query
#ifdef WITH_ROUTED_APPLY
			    && n!=sizeof(struct rc_l2_get)
#endif
			    ) continue;
			if (len!=sizeof source || source.sin_family!=AF_INET ||
			    !unicast(source.sin_addr) || source.sin_port!=htons(RC_CLIENT_PORT) ||
			    memcmp(peer,datagram->mac,6) || !suitable(argv[1],source.sin_addr)) continue;
#ifdef WITH_ROUTED_APPLY
			if (n==sizeof(struct rc_l2_get)) {
				delivery_applied(&delivery,udp,&source,&query,poller[3].revents & POLLIN);
				continue;
			}
#endif
			if (n==sizeof query) {
				delivery_query(&delivery,udp,&source,&query);
				continue;
			}
			p=&datagram->p;
		} else {
			uint8_t raw[ETH_HLEN+sizeof(struct rc_query)];
			ssize_t n=recv(s,raw,sizeof raw,MSG_TRUNC);
			if (n<0 && errno!=EINTR) die("recv");
			if (n<(ssize_t)sizeof f || n>(ssize_t)sizeof raw) continue;
			memcpy(&f,raw,sizeof f);
			if (memcmp(peer,f.src,6) || f.type[0]!=(RC_TYPE>>8) ||
			    f.type[1]!=(uint8_t)RC_TYPE) continue;
			if (n!=sizeof f) {
				if (!l2 || memcmp(f.dst,self,6)) continue;
				struct config_frame out={.type={RC_TYPE>>8,(uint8_t)RC_TYPE}};
				size_t size=delivery_l2(&delivery,raw+ETH_HLEN,n-ETH_HLEN,&out.payload);
				if (!size) continue;
				memcpy(out.src,self,6);
				memcpy(out.dst,peer,6);
				if (sendto(s,&out,ETH_HLEN+size,MSG_DONTWAIT,(void*)&addr,sizeof addr)
				    !=(ssize_t)(ETH_HLEN+size)) {
#ifdef WITH_L2_APPLY
					delivery_send_failed(&delivery);
#else
					delivery.deadline=0;
#endif
				}
				continue;
			}
			if (memcmp(f.dst,f.p.kind==RC_DISCOVER?broadcast:self,6)) continue;
			p=&f.p;
		}
#ifdef WITH_ROUTED_APPLY
		if (!routed && !l2) continue;
#endif
#ifdef WITH_APPLY
		if (!delivery_m1_reply(&delivery,p,now()==last_send[routed])) continue;
#else
		if (!RC_VALID(p) || now()==last_send[routed]) continue;
#endif
		struct rc_packet response={.magic={'R','T','L','C'},.version=RC_VERSION};
		memcpy(response.seq,p->seq,2);
		if (p->kind==RC_DISCOVER && mode==UNBOUND && !memcmp(p->key,zero,RC_KEY) &&
		    !memcmp(p->reserved,zero,6)) {
			if (!pending) {
				new_key(key);
				replace(dir,"pending",key,RC_KEY,1);
				pending=dirty=1;
			}
			response.kind=RC_OFFER;
			memcpy(response.key,key,RC_KEY);
			if (routed) memcpy(response.reserved,controller,6);
		} else if ((p->kind==RC_REGISTER || p->kind==RC_HEARTBEAT) &&
		           (owned || (pending && p->kind==RC_REGISTER)) && !memcmp(key,p->key,RC_KEY)) {
			enum enrollment request=routed ? (mode==STATIC_UDP ? STATIC_UDP : UDP) : L2;
			if (mode!=UNBOUND && mode!=request) continue;
			const uint8_t *expected=request==UDP ? controller : zero;
			if (memcmp(p->reserved,expected,6)) continue;
			if (!owned) {
				if (mode==UNBOUND) {
					mode=request;
					const char *name=routed?"udp":"l2";
					replace(dir,"mode",name,strlen(name),1);
				}
				if (renameat(dir,"pending",dir,"passkey") || fsync(dir)) die("register");
				owned=1;
				pending=0;
			}
			online=dirty=1;
			seen=now();
			count++;
			response.kind=RC_ACK;
			memcpy(response.reserved,p->reserved,6);
		} else continue;
		ssize_t sent;
		if (routed) {
			uint64_t expires=(seen+75)*1000;
#ifdef WITH_ROUTED_APPLY
			if (p->kind==RC_REGISTER) expires=0;
#endif
			datagram->p=response;
			sent=sendto(udp,datagram,sizeof *datagram,0,(void*)&source,len);
			if (port && response.kind==RC_ACK)
				delivery_checkin(&delivery,source.sin_addr,mode==UDP?controller:zero,
				                 mode==STATIC_UDP,sent==sizeof *datagram ? expires : 0);
		} else {
			struct frame reply={.type={RC_TYPE>>8,(uint8_t)RC_TYPE},.p=response};
			memcpy(reply.src,self,6);
			memcpy(reply.dst,peer,6);
			sent=sendto(s,&reply,sizeof reply,0,(void*)&addr,sizeof addr);
			if (l2 && response.kind==RC_ACK) {
				uint64_t expires=sent==sizeof reply ? (seen+75)*1000 : 0;
#ifdef WITH_L2_APPLY
				/* REGISTER (including reconnect) requires a new heartbeat. */
				if (p->kind==RC_REGISTER) expires=0;
#endif
				delivery_checkin(&delivery,(struct in_addr){0},zero,0,expires);
			}
		}
		if (sent<0) perror("sendto");
		else last_send[routed]=now();
	}
}
