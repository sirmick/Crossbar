#define _POSIX_C_SOURCE 200809L
#include "publication.h"
#include "sha256.h"
#include <assert.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void vector(const char *input, const char *expected)
{
	uint8_t digest[32];
	char hex[65];
	sha256(input,strlen(input),digest);
	for (int i=0;i<32;i++) snprintf(hex+2*i,3,"%02x",digest[i]);
	assert(!strcmp(hex,expected));
}

int main(int argc, char **argv)
{
	vector("","e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	vector("abc","ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	vector("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
	       "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
	assert(argc==2);
	int dir=open(argv[1],O_DIRECTORY|O_RDONLY);
	assert(dir>=0);
	int fd=openat(dir,"passkey",O_RDONLY);
	uint8_t key[RC_KEY], mac[]={2,0xab,0xcd,0,0,1};
	assert(fd>=0 && read(fd,key,sizeof key)==RC_KEY);
	close(fd);
	struct publication out;
	if (publication_load(dir,mac,key,0,&out)) return 1;
	assert(publication_current(dir,&out));
	mac[5]++;
	struct publication wrong;
	assert(publication_load(dir,mac,key,0,&wrong)==-1);
	printf("%s %s %" PRIu64 " %zu\n",out.machine,out.build,out.revision,out.length);
	fwrite(out.digest,1,sizeof out.digest,stdout);
	fwrite(out.data,1,out.length,stdout);
	fflush(stdout);
	int command=getchar();
	if (command=='c') {
		/* Force the cached inode and timestamps to collide with the
		 * replacement, independently of filesystem allocation policy. */
		struct stat replacement;
		assert(!fstatat(dir,"published",&replacement,AT_SYMLINK_NOFOLLOW));
		assert(out.stamp.st_size==replacement.st_size);
		out.stamp=replacement;
	}
	if (command!=EOF) assert(!publication_current(dir,&out));
	return 0;
}
