/* Synthetic fixture only. No real registry validation or RC1 data. */
#ifndef DELIVERY_TEST
#error "Use delivery.mk for the isolated test build"
#endif
#define _GNU_SOURCE
#include "publication.h"
#include <fcntl.h>
#include <string.h>
int publication_load(int dir,const uint8_t mac[6],const uint8_t key[RC_KEY],int l2, struct publication *out)
{
	if (l2) return -1;
	(void)mac; (void)key;
	*out=(struct publication){.machine="SWGT024_V2_0_UNMANAGED",.build="v1",
		.revision=0x8000000000000001ULL,.length=513,.digest={1},.data={42}};
	return fstatat(dir,"published",&out->stamp,0);
}
int publication_current(int dir,const struct publication *loaded)
{
	struct stat st;
	return !fstatat(dir,"published",&st,0) && st.st_ino==loaded->stamp.st_ino;
}
