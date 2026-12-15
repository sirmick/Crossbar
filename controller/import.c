#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../shared/controller.h"

static int mac(const char *s, char id[13])
{
	if (strlen(s)!=17) return 0;
	for (int i=0;i<12;i++) {
		int pos=i+i/2;
		unsigned char c=s[pos];
		if ((i && !(i%2) && s[pos-1]!=':') || !isxdigit(c)) return 0;
		id[i]=tolower(c);
	}
	id[12]=0;
	return strchr("02468ace",id[1]) && strcmp(id,"000000000000");
}

static int private_dir(int parent, const char *name)
{
	int fd=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
	struct stat st;
	if (fd<0 || fstat(fd,&st) || st.st_uid!=geteuid() || (st.st_mode&077))
		return -1;
	return fd;
}

/* Missing is distinct from unreadable, including dangling symlinks. */
static int read_private(int dir, const char *name, char *data, size_t limit)
{
	int fd=openat(dir,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
	if (fd<0) return errno==ENOENT ? 0 : -1;
	struct stat st;
	int n=-1;
	if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() &&
	    !(st.st_mode&077) && st.st_size>0 && st.st_size<=(off_t)limit &&
	    read(fd,data,limit)==st.st_size)
		n=st.st_size;
	return close(fd) ? -1 : n;
}

static int absent(int dir, const char *name)
{
	struct stat st;
	return fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT;
}

static int enrolled(int root, int dir)
{
	char key[RC_KEY], mode[6], id[6];
	if (read_private(dir,"passkey",key,sizeof key)!=RC_KEY) return 0;
	for (int i=0;i<RC_KEY;i++)
		if (!isdigit((unsigned char)key[i]) && (key[i]<'a' || key[i]>'f')) return 0;
	if (!absent(dir,"pending") || !absent(dir,"discovered")) return 0;
	int n=read_private(dir,"mode",mode,sizeof mode);
	if (n==3 && !memcmp(mode,"udp",3))
		return read_private(root,"controller-id",id,6)==6 && (id[0]&3)==2;
	return n==0 || (n==2 && !memcmp(mode,"l2",2)) ||
	       (n==6 && !memcmp(mode,"static",6));
}

/* M2 public export allowlist. Match the whole path, including every index.
 * Only explicit additions here can admit a new field before M3. */
#define BOOL "on off"
#define STP_LINK(p) {p "enabled",BOOL}, {p "edge","auto on off"}, \
	{p "cost","u32"}, {p "priority","u8"}, {p "guard","none bpdu root"}, \
	{p "filter",BOOL}, {p "p2p","auto on off"}
static const struct { const char *path, *type; } fields[]={
	{"sys.hostname","str23"}, {"sys.led","on ports_off off"}, {"sys.mac","mac"},
	{"syslog.enabled",BOOL}, {"syslog.server","ip"}, {"syslog.port","u16"},
	{"dns.server1","ip"}, {"dns.server2","ip"},
	{"ntp.enabled",BOOL}, {"ntp.server","str47"}, {"ntp.interval_min","u16"},
	{"ntp.timezone","tz"}, {"ntp.dst","off eu us"},
	{"web.session_timeout_s","u16"},
	{"mgmt.mode","static dhcp"}, {"mgmt.ip","ip"}, {"mgmt.netmask","ip"},
	{"mgmt.gateway","ip"}, {"mgmt.vlan","u16"},
	{"vlan.#.name","str15"}, {"vlan.#.members","mask"}, {"vlan.#.tagged","mask"},
	{"lag.#.mode","off static lacp"}, {"lag.#.members","mask"},
	{"lag.#.hash","+spa smac dmac sip dip sport dport"},
	{"port.#.name","str31"}, {"port.#.enabled",BOOL},
	{"port.#.speed","auto 10m 100m 1g 2g5 5g 10g"}, {"port.#.duplex","auto full half"},
	{"port.#.mtu","u16"}, {"port.#.pvid","u16"}, {"port.#.ingress","all tagged untagged"},
	{"port.#.ingress_filter",BOOL}, {"port.#.lldp","permit block"}, {"port.#.eee",BOOL},
	{"port.#.eee_speeds","+100m 1g 2g5 5g 10g"}, {"port.#.isolate","mask"},
	{"port.#.bw_in_kbps","u32"}, {"port.#.bw_in_mode","fc drop"}, {"port.#.bw_out_kbps","u32"},
	{"port.#.storm.*.rate","u32"}, {"port.#.storm.*.unit","pps kbps"},
	{"stp.enabled",BOOL}, {"stp.version","rstp stp"}, {"stp.priority","u8"},
	{"stp.hello_s","u8"}, {"stp.maxage_s","u8"}, {"stp.fwd_delay_s","u8"},
	{"stp.txhold","u8"}, {"stp.pathcost","long short"}, {"stp.bpdu","flood filter"},
	STP_LINK("stp.port.#."), STP_LINK("stp.lag.#."),
	{"igmp.enabled",BOOL}, {"lldp.enabled",BOOL}, {"loop.enabled",BOOL},
	{"mirror.enabled",BOOL}, {"mirror.port","port"}, {"mirror.rx","mask"}, {"mirror.tx","mask"}
};

static int decimal(const char **s, unsigned long max)
{
	if (!isdigit(**s) || (**s=='0' && isdigit((*s)[1]))) return 0;
	char *end;
	errno=0;
	unsigned long n=strtoul(*s,&end,10);
	*s=end;
	return !errno && n<=max;
}

static int matches(const char *pattern, const char *s)
{
	int max=!strncmp(pattern,"vlan.",5) ? 4094 : strstr(pattern,"lag.") ? 4 : 9;
	for (;*pattern;pattern++) {
		if (*pattern=='#') {
			if (*s=='0' || !decimal(&s,max)) return 0;
		} else if (*pattern=='*') {
			if (strncmp(s,"bcast.",6) && strncmp(s,"mcast.",6) &&
			    strncmp(s,"ucast.",6) && strncmp(s,"umcast.",7)) return 0;
			s=strchr(s,'.');
		} else if (*s++!=*pattern) return 0;
	}
	return !*s;
}

static int ports(const char *s, int single)
{
	if (!strcmp(s,"none")) return 1;
	int prev=0;
	for (;;) {
		if (!strcmp(s,"cpu")) return 1;
		if (*s<'1' || *s>'9' || *s<=prev) return 0;
		prev=*s++;
		if (!single && *s=='-') {
			s++;
			if (*s<=prev || *s>'9') return 0;
			prev=*s++;
		}
		if (!*s) return 1;
		if (single || *s++!=',') return 0;
	}
}

/* Flags appear in schema order. */
static int words(const char *list, const char *s)
{
	int flags=*list=='+';
	if (flags && !strcmp(s,"none")) return 1;
	list+=flags;
	while (*list) {
		size_t n=strcspn(list," ");
		if (!strncmp(s,list,n)) {
			if (!s[n]) return 1;
			if (flags && s[n]==',') s+=n+1;
		}
		list+=n;
		if (*list) list++;
	}
	return 0;
}

static int value(const char *type, const char *s)
{
	if (!strncmp(type,"str",3)) {
		/* A new VLAN can be represented solely by an empty name.
		 * An empty NTP server differs from its nonempty default. */
		if (!*s) return !strcmp(type,"str15") || !strcmp(type,"str47");
		return *s!=' ' && strlen(s)<=(size_t)atoi(type+3);
	}
	if (!strcmp(type,"ip")) {
		for (int i=0;i<4;i++)
			if (!decimal(&s,255) || (i<3 && *s++!='.')) return 0;
		return !*s;
	}
	if (!strcmp(type,"tz"))
		return strlen(s)==6 && (*s=='+' || *s=='-') && isdigit(s[1]) &&
		       isdigit(s[2]) && s[3]==':' && s[4]>='0' && s[4]<='5' && isdigit(s[5]);
	if (!strcmp(type,"mac")) {
		char id[13];
		return !strcmp(s,"auto") || mac(s,id);
	}
	if (!strcmp(type,"mask") || !strcmp(type,"port")) return ports(s,*type=='p');
	if (!strcmp(type,"u8")) return decimal(&s,UINT8_MAX) && !*s;
	if (!strcmp(type,"u16")) return decimal(&s,UINT16_MAX) && !*s;
	if (!strcmp(type,"u32")) return decimal(&s,UINT32_MAX) && !*s;
	return words(type,s);
}

enum { MAX_REPLY=32768, MAX_LINES=1024, MAX_LINE=128 };
static char reply[MAX_REPLY+1];
static struct { char *path, *value; } records[MAX_LINES];

static int record(char *line, int n)
{
	char *space=strchr(line,' ');
	if (!space) return 0;
	*space++=0;
	int del=!strcmp(line,"del");
	char *path=del ? space : line;
	if (del) {
		if (!matches("vlan.#",path)) return 0;
	} else {
		size_t i=0;
		while (i<sizeof fields/sizeof fields[0] && !matches(fields[i].path,path)) i++;
		if (i==sizeof fields/sizeof fields[0] || !value(fields[i].type,space)) return 0;
	}
	for (int i=0;i<n;i++) {
		const char *other=records[i].path;
		if (!strcmp(path,other)) return 0;
		/* A deleted entry cannot also carry fields. */
		if (del || !records[i].value) {
			size_t len=strlen(del ? path : other);
			const char *field=del ? other : path;
			if (!strncmp(path,other,len) && field[len]=='.') return 0;
		}
	}
	records[n].path=path;
	records[n].value=del ? NULL : space;
	return 1;
}

static int parse(void)
{
	size_t size=fread(reply,1,sizeof reply,stdin);
	if (size>MAX_REPLY || ferror(stdin) || !feof(stdin)) return 0;
	int n=0;
	char *line=reply;
	for (char *p=reply;p<reply+size;p++) {
		if (*p=='\r' && p+1<reply+size && p[1]=='\n') *p++=0;
		if (*p=='\n') {
			*p=0;
			if (!strcmp(line,"ok")) return p+1==reply+size ? n : 0;
			if (n==MAX_LINES || !record(line,n++)) return 0;
			line=p+1;
		} else if (p-line>=MAX_LINE || *p<' ' || *p>'~' || *p=='"' || *p=='\\')
			return 0;
	}
	return 0;
}

static int publish(int dir, int n)
{
	char tmp[48];
	snprintf(tmp,sizeof tmp,".import.%ld",(long)getpid());
	int fd=openat(dir,tmp,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
	if (fd<0) return 0;
	int ok=!fchmod(fd,0600);
	for (int i=0;ok && i<n;i++) {
		char buf[MAX_LINE+8];
		int len=records[i].value ?
			snprintf(buf,sizeof buf,"set %s %s\n",records[i].path,records[i].value) :
			snprintf(buf,sizeof buf,"del %s\n",records[i].path);
		ok=len>0 && (size_t)len<sizeof buf && write(fd,buf,len)==len;
	}
	if (ok && fsync(fd)) ok=0;
	if (close(fd)) ok=0;
	/* linkat never replaces a competing import or follows a destination symlink. */
	if (ok && linkat(dir,tmp,dir,"config.om",0)) ok=0;
	if (unlinkat(dir,tmp,0)) ok=0;
	if (fsync(dir)) ok=0;
	return ok;
}

int main(int argc, char **argv)
{
	char id[13];
	if (argc!=3 || !mac(argv[2],id)) {
		fprintf(stderr,"usage: rtlpg-import REGISTRY SWITCH-MAC\n");
		return 2;
	}
	int n=parse();
	if (!n) {
		fprintf(stderr,"invalid or empty saved reply\n");
		return 1;
	}
	/* A trailing slash would force traversal before O_NOFOLLOW. */
	size_t len=strlen(argv[1]);
	while (len>1 && argv[1][len-1]=='/') argv[1][--len]=0;
	int root=private_dir(AT_FDCWD,argv[1]);
	int dir=root<0 ? -1 : private_dir(root,id);
	if (dir<0 || !enrolled(root,dir)) {
		fprintf(stderr,"invalid enrollment\n");
		return 1;
	}
	if (!publish(dir,n)) {
		fprintf(stderr,"snapshot exists or publication failed; check registry\n");
		return 1;
	}
	return 0;
}
