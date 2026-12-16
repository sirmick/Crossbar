#define _POSIX_C_SOURCE 200809L
#include "publish.h"
#include "sha256.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static int padded(const uint8_t *field, size_t size)
{
	size_t n=strnlen((const char *)field,size);
	if (!n || n==size) return 0;
	for (;n<size;n++) if (field[n]) return 0;
	return 1;
}

static int valid_target(const struct published *file)
{
	const char *machine=(const char *)file->machine, *build=(const char *)file->build;
	if (!padded(file->machine,RC_MACHINE_LEN) || !padded(file->build,RC_BUILD_LEN))
		return 0;
	if (strcmp(machine,"KEEPLINK_KP_9000_9XHPML_V1_2") &&
	    strcmp(machine,"SWGT024_V2_0_UNMANAGED")) return 0;
	return strspn(build,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-")
	       ==strlen(build);
}

static void binding(const uint8_t mac[6], const uint8_t key[RC_KEY], int l2, uint8_t out[32])
{
	/* Preserve M3D bindings verbatim. Separate L2 even if a mode changes. */
	uint8_t input[6+RC_KEY+2];
	memcpy(input,mac,6);
	memcpy(input+6,key,RC_KEY);
	memcpy(input+6+RC_KEY,"l2",2);
	sha256(input,6+RC_KEY+(l2 ? 2 : 0),out);
}

static void checksum(const struct published *file, size_t size, uint8_t out[32])
{
	sha256((const uint8_t *)file+sizeof file->checksum,size-sizeof file->checksum,out);
}

size_t publication_pack(struct published *file, const uint8_t mac[6],
                        const uint8_t key[RC_KEY], int l2, uint64_t revision,
                        const char *machine, const char *build,
                        const uint8_t *data, size_t length)
{
	if (!revision || strlen(machine)>=RC_MACHINE_LEN || strlen(build)>=RC_BUILD_LEN ||
	    length<8 || length>TFTP_LIMIT) return 0;
	memset(file,0,HEADER_SIZE);
	memcpy(file->magic,"RCP1",4);
	memcpy(file->machine,machine,strlen(machine));
	memcpy(file->build,build,strlen(build));
	if (!valid_target(file)) return 0;
	binding(mac,key,l2,file->binding);
	for (int i=7;i>=0;i--,revision>>=8) file->revision[i]=revision;
	memcpy(file->data,data,length);
	checksum(file,HEADER_SIZE+length,file->checksum);
	return HEADER_SIZE+length;
}

static int valid_file(const struct stat *st)
{
	return S_ISREG(st->st_mode) && st->st_uid==geteuid() && !(st->st_mode&077) &&
	       st->st_size>=(off_t)HEADER_SIZE+8 && st->st_size<=(off_t)sizeof(struct published);
}

/* Keep the inode pinned until the final pathname check. */
static int current(int dir, const struct stat *old)
{
	struct stat st;
	return !fstatat(dir,PUBLISHED,&st,AT_SYMLINK_NOFOLLOW) && valid_file(&st) &&
	       st.st_dev==old->st_dev && st.st_ino==old->st_ino && st.st_size==old->st_size &&
	       st.st_ctim.tv_sec==old->st_ctim.tv_sec && st.st_ctim.tv_nsec==old->st_ctim.tv_nsec &&
	       st.st_mtim.tv_sec==old->st_mtim.tv_sec && st.st_mtim.tv_nsec==old->st_mtim.tv_nsec;
}

static uint64_t decode_revision(const uint8_t bytes[8])
{
	uint64_t revision=0;
	for (unsigned i=0;i<8;i++) revision=(revision<<8)|bytes[i];
	return revision;
}

int publication_current(int dir, const struct publication *loaded)
{
	/* Inodes can be reused within one timestamp tick between wakes.
	 * Read only the monotonic revision from the immutable publication. */
	int fd=openat(dir,PUBLISHED,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
	if (fd<0) return 0;
	struct stat st;
	uint8_t bytes[8];
	int ok=!fstat(fd,&st) && valid_file(&st) &&
	       st.st_dev==loaded->stamp.st_dev && st.st_ino==loaded->stamp.st_ino &&
	       pread(fd,bytes,sizeof bytes,offsetof(struct published,revision))==sizeof bytes &&
	       decode_revision(bytes)==loaded->revision && current(dir,&loaded->stamp);
	return !close(fd) && ok;
}

static int valid_contents(const struct published *file, size_t size)
{
	uint8_t digest[32];
	checksum(file,size,digest);
	return !memcmp(file->checksum,digest,32) && !memcmp(file->magic,"RCP1",4) &&
	       valid_target(file) && !memcmp(file->data,"\0RC1",4) &&
	       file->data[4]+256u*file->data[5]==size-HEADER_SIZE-8;
}

/* Only ENOENT on the initial open means no revision floor. */
static int read_file(int dir, struct published *file, struct stat *st, uint64_t *revision)
{
	int fd=openat(dir,PUBLISHED,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
	if (fd<0) return errno==ENOENT ? 0 : -1;
	int ok=!fstat(fd,st) && valid_file(st) && read(fd,file,sizeof *file)==st->st_size &&
	       valid_contents(file,st->st_size) && current(dir,st);
	if (close(fd) || !ok) return -1;
	*revision=decode_revision(file->revision);
	return *revision ? 1 : -1;
}

/* A rotated key revokes delivery but does not reset device history. */
int publication_newer(int dir, uint64_t revision)
{
	struct published file;
	struct stat st;
	uint64_t previous=0;
	return read_file(dir,&file,&st,&previous)>=0 && revision>previous;
}

int publication_load(int dir, const uint8_t mac[6], const uint8_t key[RC_KEY],
                     int l2, struct publication *out)
{
	struct published file;
	struct stat st;
	uint64_t revision;
	if (read_file(dir,&file,&st,&revision)!=1) return -1;
	uint8_t expected[32];
	binding(mac,key,l2,expected);
	if (memcmp(expected,file.binding,sizeof expected)) return -1;
	out->stamp=st;
	out->revision=revision;
	memcpy(out->machine,file.machine,RC_MACHINE_LEN);
	memcpy(out->build,file.build,RC_BUILD_LEN);
	out->length=st.st_size-HEADER_SIZE;
	memcpy(out->data,file.data,out->length);
	sha256(out->data,out->length,out->digest);
	return 0;
}
