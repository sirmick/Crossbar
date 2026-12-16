#define _POSIX_C_SOURCE 200809L
#include "compile.h"
#include "publish.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

static int parse_mac(const char *s, uint8_t mac[6], char id[13])
{
	if (strlen(s)!=17) return 0;
	for (int i=0;i<6;i++) {
		if (i && *s++!=':') return 0;
		if (!isxdigit((unsigned char)s[0]) || !isxdigit((unsigned char)s[1])) return 0;
		char octet[]={s[0],s[1],0};
		mac[i]=strtoul(octet,NULL,16);
		snprintf(id+2*i,3,"%02x",mac[i]);
		s+=2;
	}
	return !(mac[0]&1) && memcmp(mac,(uint8_t[6]){0},6);
}

static int open_private(int parent, const char *name, int directory)
{
	int fd=openat(parent,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|(directory ? O_DIRECTORY : 0));
	struct stat st;
	if (fd<0) return -1;
	if (fstat(fd,&st) || st.st_uid!=geteuid() || (st.st_mode&077) ||
	    (!directory && !S_ISREG(st.st_mode))) {
		close(fd);
		return -1;
	}
	return fd;
}

static int read_private(int dir, const char *name, uint8_t *data, size_t limit)
{
	int fd=open_private(dir,name,0);
	if (fd<0) return -1;
	struct stat st;
	int n=-1;
	if (!fstat(fd,&st) && st.st_size>0 && st.st_size<=(off_t)limit &&
	    read(fd,data,limit)==st.st_size) n=st.st_size;
	return close(fd) ? -1 : n;
}

static int absent(int dir, const char *name)
{
	struct stat st;
	return fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT;
}

static int enrolled(int root, int dir, int l2, uint8_t key[RC_KEY])
{
	uint8_t mode[6], id[6];
	if (read_private(dir,"passkey",key,RC_KEY)!=RC_KEY) return 0;
	for (int i=0;i<RC_KEY;i++)
		if (!isdigit(key[i]) && (key[i]<'a' || key[i]>'f')) return 0;
	if (!absent(dir,"pending") || !absent(dir,"discovered")) return 0;
	int n=read_private(dir,"mode",mode,sizeof mode);
	if (l2) return n==2 && !memcmp(mode,"l2",2);
	if (n==3 && !memcmp(mode,"udp",3))
		return read_private(root,"controller-id",id,6)==6 && (id[0]&3)==2;
	return n==6 && !memcmp(mode,"static",6);
}

static int commit(int dir, const struct published *file, size_t size)
{
	/* Only this writer holds the device lock. Recover interrupted staging. */
	const char *tmp=".published.tmp";
	if (unlinkat(dir,tmp,0) && errno!=ENOENT) return 0;
	int fd=openat(dir,tmp,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
	if (fd<0) return 0;
	int ok=write(fd,file,size)==(ssize_t)size && !fsync(fd);
	if (close(fd)) ok=0;
	if (!ok || renameat(dir,tmp,dir,PUBLISHED)) {
		unlinkat(dir,tmp,0);
		return 0;
	}
	if (fsync(dir)) {
		fprintf(stderr,"publication visible but directory sync failed\n");
		return 0;
	}
	return 1;
}

static int publish(char **args, int l2)
{
	char id[13], *end;
	uint8_t mac[6], key[RC_KEY];
	if (!parse_mac(args[2],mac,id) || args[5][0]<'1' || args[5][0]>'9') return 0;
	errno=0;
	unsigned long long revision=strtoull(args[5],&end,10);
	if (errno || *end || revision>UINT64_MAX) return 0;

	int root=open_private(AT_FDCWD,args[1],1);
	if (root<0) return 0;
	int dir=open_private(root,id,1);
	/* These descriptors and the lock live until the CLI exits. */
	if (dir<0 || flock(dir,LOCK_EX) || !enrolled(root,dir,l2,key) ||
	    !publication_newer(dir,revision)) return 0;
	int fd=open_private(dir,"config.om",0);
	if (fd<0) return 0;
	FILE *in=fdopen(fd,"r");
	if (!in) return 0;
	size_t length;
	const uint8_t *data=compile_config(args[3],in,&length);
	if (fclose(in) || !data) return 0;
	struct published file;
	size_t size=publication_pack(&file,mac,key,l2,revision,args[3],args[4],data,length);
	return size && commit(dir,&file,size);
}

int main(int argc, char **argv)
{
	int l2=argc==7 && !strcmp(argv[1],"--l2");
	if (argc!=6+l2) {
		fprintf(stderr,"usage: rtlpg-publish [--l2] REGISTRY SWITCH-MAC MACHINE BUILD REVISION\n");
		return 2;
	}
	umask(077);
	if (!publish(argv+l2,l2)) {
		fprintf(stderr,"cannot confirm publication\n");
		return 1;
	}
	return 0;
}
