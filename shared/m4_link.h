#ifndef RTLPG_M4_LINK_H
#define RTLPG_M4_LINK_H

/* Experimental M4 link. Same request payload on Ethernet and UDP.
 * Header bytes: kind, block, echoed request sequence (4), revision (8),
 * length (2), reserved (6). Multibyte fields are big endian. */
enum { M4_PING = 1, M4_QUERY, M4_GET, M4_APPLIED };
#define M4_HEADER 22
#define M4_BLOCK 480
#endif
