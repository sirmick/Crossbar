#include "sha256.h"
#include "../shared/sha256_core.h"
#include <string.h>

static void compress(uint32_t state[8], const uint8_t block[64])
{
	uint32_t w[16], v[8];
	memcpy(v, state, sizeof v);
	for (unsigned i = 0; i < 64; ++i)
		compress_round(w, v, i, block);
	for (unsigned i = 0; i < 8; ++i)
		state[i] += v[i];
}

void sha256(const void *data, size_t size, uint8_t digest[32])
{
	uint32_t state[8];
	memcpy(state, iv, sizeof state);
	const uint8_t *p=data;
	uint64_t bits=(uint64_t)size*8;
	while (size>=64) {
		compress(state,p);
		p+=64;
		size-=64;
	}
	uint8_t tail[128]={0};
	size_t end=size<56 ? 64 : 128;
	if (size) memcpy(tail,p,size);
	tail[size]=0x80;
	for (unsigned i=0;i<8;i++) tail[end-1-i]=bits>>(8*i);
	compress(state,tail);
	if (end==128) compress(state,tail+64);
	for (unsigned i=0;i<32;i++) digest[i]=state[i/4]>>(24-8*(i%4));
}
