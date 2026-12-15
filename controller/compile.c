#define _POSIX_C_SOURCE 200809L
#include "compile.h"
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
enum type { T_STR, T_BOOL, T_ENUM, T_FLAGS, T_U8, T_U16, T_U32, T_TZ,
            T_MAC, T_IPV4, T_MASK4, T_PORT, T_PMASK };
struct field {
	const char *name;
	unsigned id, offset, size;
	enum type type;
	int arg, lo, hi;
	const char *words;
};
struct instance {
	const char *path;
	unsigned id, index, logical;
	uint32_t allowed;
	unsigned count;
	const struct field *fields;
	const uint8_t *defaults;
	unsigned size;
};
struct board {
	const char *name;
	uint8_t logical[10], sfp[9];
	unsigned ten_g;
	const uint8_t *initial;
	const struct instance *instances;
	unsigned count;
};
#include "build/codec.inc"

/* One invocation, bounded storage. Values are always in wire byte order. */
static const struct board *board;
struct row {
	uint32_t seen;
	uint8_t data[ROW_SIZE];
};
static struct row rows[ROW_COUNT];
static struct vlan {
	unsigned vid;
	struct row row;
} vlans[VLAN_LIMIT+1]; /* VLAN 1 may be deleted after all additions */
static unsigned nvlans;
static uint8_t deleted[VID_MAX+1];

static unsigned le16(const uint8_t *p)
{
	return p[0] | p[1]<<8;
}

static void put16(uint8_t *p, unsigned v)
{
	p[0]=v;
	p[1]=v>>8;
}

/* Consume one canonical unsigned decimal component. */
static int number(const char **s, int max)
{
	if (!isdigit(**s) || (**s=='0' && isdigit((*s)[1]))) return -1;
	int v=0;
	do {
		int d=*(*s)++-'0';
		if (v>max/10 || (v==max/10 && d>max%10)) return -1;
		v=v*10+d;
	} while (isdigit(**s));
	return v;
}

static int word(const char *words, const char *s, size_t len)
{
	for (int i=0;*words;i++) {
		size_t n=strcspn(words," ");
		if (len==n && !memcmp(words,s,n)) return i;
		words+=n;
		if (*words) words++;
	}
	return -1;
}

static int port_mask(const char *s, int cpu)
{
	if (!strcmp(s,"none")) return 0;
	if (!strcmp(s,"all")) {
		int mask=cpu ? 1<<CPU_PORT : 0;
		for (int i=1;i<=9;i++)
			if (board->logical[i]!=255) mask|=1<<board->logical[i];
		return mask;
	}
	int mask=0;
	for (;;) {
		if (cpu && !strcmp(s,"cpu")) return mask | (1<<CPU_PORT);
		int first=number(&s,9), last=first;
		if (*s=='-') {
			s++;
			last=number(&s,9);
		}
		if (first<1 || last<first) return -1;
		for (int i=first;i<=last;i++) {
			int lp=board->logical[i];
			if (lp==255 || (mask & (1<<lp))) return -1;
			mask|=1<<lp;
		}
		if (!*s) return mask;
		if (*s++!=',') return -1;
	}
}

static int parse_value(const struct field *f, const char *s, uint8_t *p)
{
	int v;
	switch (f->type) {
	case T_STR:
		if (strlen(s)>(unsigned)f->arg || *s==' ') return 0;
		memset(p,0,f->size);
		memcpy(p,s,strlen(s));
		return 1;
	case T_BOOL:
		if (strcmp(s,"on") && strcmp(s,"off")) return 0;
		*p=!strcmp(s,"on");
		return 1;
	case T_ENUM:
		v=word(f->words,s,strlen(s));
		if (v<0) return 0;
		*p=v;
		return 1;
	case T_FLAGS:
		*p=0;
		if (!strcmp(s,"none")) return 1;
		for (;;) {
			size_t n=strcspn(s,",");
			v=word(f->words,s,n);
			if (v<0 || (*p & (1<<v))) return 0;
			*p|=1<<v;
			s+=n;
			if (!*s) return 1;
			s++;
		}
	case T_U8: case T_U16: case T_U32:
		v=number(&s,f->hi);
		if (v<f->lo || *s) return 0;
		for (unsigned i=0;i<f->size;i++) p[i]=(unsigned)v>>(8*i);
		return 1;
	case T_TZ:
		if (strlen(s)!=6 || (*s!='+' && *s!='-') || !isdigit(s[1]) ||
		    !isdigit(s[2]) || s[3]!=':' ||
		    (strcmp(s+4,"00") && strcmp(s+4,"30") && strcmp(s+4,"45"))) return 0;
		v=((s[1]-'0')*10+s[2]-'0')*60+atoi(s+4);
		if (*s=='-') v=-v;
		if (v<f->lo || v>f->hi) return 0;
		put16(p,v);
		return 1;
	case T_MAC:
		if (f->arg && !strcmp(s,"auto")) return 1;
		if (strlen(s)!=17) return 0;
		for (int i=0;i<6;i++,s+=2) {
			if (i && *s++!=':') return 0;
			if (!isxdigit(s[0]) || !isxdigit(s[1])) return 0;
			char hex[]={s[0],s[1],0};
			p[i]=strtoul(hex,NULL,16);
		}
		return !(p[0]&1) && (p[0] || p[1] || p[2]);
	case T_IPV4: case T_MASK4: {
		uint32_t ip=0;
		for (int i=0;i<4;i++) {
			if (i && *s++!='.') return 0;
			v=number(&s,255);
			if (v<0) return 0;
			p[i]=v;
			ip=ip<<8 | v;
		}
		return !*s && (f->type!=T_MASK4 || !(~ip & (~ip+1)));
	}
	case T_PORT:
		if (f->arg && !strcmp(s,"none")) return 1;
		v=number(&s,9);
		if (v<1 || *s || board->logical[v]==255) return 0;
		*p=board->logical[v];
		return 1;
	case T_PMASK:
		v=port_mask(s,f->arg);
		if (v<0) return 0;
		put16(p,v);
		return 1;
	}
	return 0;
}

static int set_field(const struct instance *obj, struct row *row,
                     const char *field, const char *value)
{
	for (unsigned i=0;i<obj->count;i++) {
		const struct field *f=obj->fields+i;
		if (strcmp(field,f->name)) continue;
		uint32_t bit=UINT32_C(1)<<i;
		if (!(obj->allowed & bit) || (row->seen & bit)) return 0;
		row->seen|=bit;
		return parse_value(f,value,row->data+f->offset);
	}
	return 0;
}

static int vlan_line(const struct instance *obj, const char *s, const char *value)
{
	int key=number(&s,VID_MAX);
	if (key<VID_MIN || deleted[key]) return 0;
	unsigned pos=0;
	while (pos<nvlans && vlans[pos].vid<(unsigned)key) pos++;
	struct vlan *v=vlans+pos;
	int exists=pos<nvlans && v->vid==(unsigned)key;
	if (!value) {
		if (*s || (exists && v->row.seen)) return 0;
		deleted[key]=1;
		if (exists) {
			nvlans--;
			memmove(v,v+1,(nvlans-pos)*sizeof *v);
		}
		return 1;
	}
	if (*s++!='.') return 0;
	if (!exists) {
		if (nvlans==COUNT(vlans)) return 0;
		memmove(v+1,v,(nvlans-pos)*sizeof *v);
		nvlans++;
		*v=(struct vlan){.vid=key};
		memcpy(v->row.data,obj->defaults,obj->size);
	}
	return set_field(obj,&v->row,s,value);
}

static int command(char *line)
{
	char *path=line+4, *value=NULL;
	if (!strncmp(line,"set ",4)) {
		value=strchr(path,' ');
		if (!value) return 0;
		*value++=0;
		/* txt2bin strips trailing whitespace. Don't silently change a string. */
		if (*value && value[strlen(value)-1]==' ') return 0;
	} else if (strncmp(line,"del ",4)) return 0;
	for (unsigned i=0;i<board->count;i++) {
		const struct instance *obj=board->instances+i;
		size_t len=strlen(obj->path);
		if (strncmp(path,obj->path,len) || path[len]!='.') continue;
		if (obj->id==OBJ_VLAN) return vlan_line(obj,path+len+1,value);
		if (value && set_field(obj,&rows[i],path+len+1,value)) return 1;
	}
	return 0;
}

static int read_config(FILE *in)
{
	enum { MAX_LINES=1024, MAX_LINE=128+4 };
	char line[MAX_LINE+1];
	unsigned n=0, len=0;
	int c;
	while ((c=fgetc(in))!=EOF) {
		if (c=='\r' && (c=fgetc(in))!='\n') return 0;
		if (c=='\n') {
			line[len]=0;
			if (++n>MAX_LINES || !command(line)) {
				fprintf(stderr,"invalid declaration on line %u\n",n);
				return 0;
			}
			len=0;
		} else {
			if (len==MAX_LINE || c<' ' || c>'~' || c=='"' || c=='\\') return 0;
			line[len++]=c;
		}
	}
	return !ferror(in) && n && !len;
}

static int known(unsigned vid)
{
	if (!vid) return 1;
	for (unsigned i=0;i<nvlans;i++)
		if (vlans[i].vid==vid) return 1;
	return 0;
}

static int valid_port(unsigned lp, const uint8_t *p)
{
	if (!known(le16(p+PORT_PVID)) || ((p[PORT_BW_IN_KBPS]|p[PORT_BW_OUT_KBPS])&15))
		return 0;
	int speed=p[PORT_SPEED];
	if (board->sfp[lp]) return speed!=E_PORT_SPEED_10M && speed!=E_PORT_SPEED_5G;
	if (p[PORT_DUPLEX]!=E_PORT_DUPLEX_AUTO && speed!=E_PORT_SPEED_10M &&
	    speed!=E_PORT_SPEED_100M) return 0;
	return (speed!=E_PORT_SPEED_5G && speed!=E_PORT_SPEED_10G) ||
	       (board->ten_g & (1u<<lp));
}

/* Mirror om_check_* on the final state, independent of declaration order.
 * A nonzero PVID must exist. Tagged ports must belong to their VLAN. */
static int validate(void)
{
	if (nvlans>VLAN_LIMIT) return 0;
	for (unsigned i=0;i<nvlans;i++) {
		const uint8_t *p=vlans[i].row.data;
		const char *name=(const char *)p+VLAN_NAME;
		if (*name && (!isalpha((unsigned char)*name) || strchr(name,' '))) return 0;
		if (le16(p+VLAN_TAGGED) & ~le16(p+VLAN_MEMBERS)) return 0;
	}
	unsigned pvid[9]={0}, used=0;
	for (unsigned i=0;i<board->count;i++) {
		const struct instance *obj=board->instances+i;
		const uint8_t *p=rows[i].data;
		switch (obj->id) {
		case OBJ_SYS:
			if (strchr((const char *)p+SYS_HOSTNAME,' ')) return 0;
			break;
		case OBJ_MGMT:
			if (!known(le16(p+MGMT_VLAN))) return 0;
			break;
		case OBJ_PORT:
			if (!valid_port(obj->logical,p)) return 0;
			pvid[obj->logical]=le16(p+PORT_PVID);
			break;
		case OBJ_PORT_STORM:
			if (p[PORT_STORM_UNIT]==E_PORT_STORM_UNIT_PPS &&
			    le16(p+PORT_STORM_RATE+2)>15) return 0;
			break;
		case OBJ_STP:
			if (2*(p[STP_FWD_DELAY_S]-1)<p[STP_MAXAGE_S] ||
			    p[STP_MAXAGE_S]<2*(p[STP_HELLO_S]+1)) return 0;
			break;
		case OBJ_STP_PORT:
			if (p[STP_PORT_PRIORITY]&15) return 0;
			break;
		case OBJ_STP_LAG:
			if (p[STP_LAG_PRIORITY]&15) return 0;
			break;
		case OBJ_MIRROR:
			if (p[MIRROR_PORT]==255) {
				if (p[MIRROR_ENABLED]) return 0;
			} else if ((le16(p+MIRROR_RX)|le16(p+MIRROR_TX)) &
			           (1u<<p[MIRROR_PORT])) return 0;
			break;
		}
	}
	for (unsigned i=0;i<board->count;i++) {
		if (board->instances[i].id!=OBJ_LAG) continue;
		const uint8_t *p=rows[i].data;
		if (!p[LAG_HASH]) return 0;
		if (p[LAG_MODE]==E_LAG_MODE_OFF) continue;
		unsigned mask=le16(p+LAG_MEMBERS), vid=UINT16_MAX;
		if (used & mask) return 0;
		used|=mask;
		for (unsigned lp=0;lp<COUNT(pvid);lp++) {
			if (!(mask & (1u<<lp))) continue;
			if (vid!=UINT16_MAX && vid!=pvid[lp]) return 0;
			vid=pvid[lp];
		}
	}
	return 1;
}

static uint8_t image[IMAGE_SIZE]={0,'R','C','1'};
static size_t length=8;

static int record(const struct instance *obj, unsigned index, const uint8_t *p)
{
	/* Leave space for a header. Commit it only for nonempty or keyed records. */
	size_t end=length+4;
	unsigned count=0;
	for (unsigned i=0;p && i<obj->count;i++) {
		const struct field *f=obj->fields+i;
		const uint8_t *value=p+f->offset;
		if (!memcmp(value,obj->defaults+f->offset,f->size)) continue;
		size_t n=f->type==T_STR ? strlen((const char *)value) : f->size;
		if (end+2+n>sizeof image) return 0;
		count++;
		image[end++]=f->id;
		image[end++]=n;
		memcpy(image+end,value,n);
		end+=n;
	}
	if (count || obj->id==OBJ_VLAN) {
		if (end>sizeof image) return 0;
		image[length]=obj->id;
		put16(image+length+1,index);
		image[length+3]=count;
		length=end;
	}
	return 1;
}

static int encode(void)
{
	for (unsigned i=0;i<board->count;i++) {
		const struct instance *obj=board->instances+i;
		if (obj->id==OBJ_VLAN) {
			if (!record(obj,0,NULL)) return 0;
			for (unsigned j=0;j<nvlans;j++)
				if (!record(obj,vlans[j].vid,vlans[j].row.data)) return 0;
		} else if (!record(obj,obj->index,rows[i].data)) return 0;
	}
	uint16_t crc=0;
	for (size_t i=8;i<length;i++) {
		crc^=image[i];
		for (int j=0;j<8;j++) crc=(crc>>1)^((crc&1) ? 0xa001 : 0);
	}
	put16(image+4,length-8);
	put16(image+6,crc);
	return 1;
}

const uint8_t *compile_config(const char *machine, FILE *in, size_t *size)
{
	if (board) return NULL; /* Single invocation, including on validation failure. */
	for (unsigned i=0;i<COUNT(boards);i++)
		if (!strcmp(machine,boards[i].name)) board=boards+i;
	if (!board) {
		fprintf(stderr,"unsupported machine\n");
		return NULL;
	}
	for (unsigned i=0;i<board->count;i++) {
		const struct instance *obj=board->instances+i;
		memcpy(rows[i].data,obj->defaults,obj->size);
		if (obj->id==OBJ_VLAN) {
			vlans[0].vid=1;
			memcpy(vlans[0].row.data,board->initial,obj->size);
			nvlans=1;
		}
	}
	if (!read_config(in) || !validate()) {
		fprintf(stderr,"invalid or unreadable configuration\n");
		return NULL;
	}
	if (!encode()) {
		fprintf(stderr,"configuration exceeds RC1 limit\n");
		return NULL;
	}
	*size=length;
	return image;
}

#ifndef COMPILE_LIBRARY
/* The rename is the commit point. Never truncate the existing file. */
static int publish(const char *path, const struct stat *input, const uint8_t *data, size_t size)
{
	struct stat st;
	if (lstat(path,&st)) {
		if (errno!=ENOENT) return 0;
	} else if (!S_ISREG(st.st_mode) ||
	           (st.st_dev==input->st_dev && st.st_ino==input->st_ino)) return 0;
	char *tmp=malloc(strlen(path)+sizeof ".XXXXXX");
	if (!tmp) return 0;
	sprintf(tmp,"%s.XXXXXX",path);
	int fd=mkstemp(tmp), ok=0;
	if (fd>=0) {
		ok=write(fd,data,size)==(ssize_t)size && !fsync(fd);
		if (close(fd)) ok=0;
		if (ok) ok=!rename(tmp,path);
		if (!ok) unlink(tmp);
	}
	free(tmp);
	return ok;
}

int main(int argc, char **argv)
{
	if (argc!=4) {
		fprintf(stderr,"usage: rtlpg-compile MACHINE config.om config.bin\n");
		return 2;
	}
	FILE *in=fopen(argv[2],"rb");
	struct stat input;
	if (!in || fstat(fileno(in),&input)) {
		fprintf(stderr,"unreadable configuration\n");
		return 1;
	}
	size_t size;
	const uint8_t *data=compile_config(argv[1],in,&size);
	if (fclose(in) || !data) return 1;
	if (!publish(argv[3],&input,data,size)) {
		fprintf(stderr,"cannot publish configuration\n");
		return 1;
	}
	return 0;
}
#endif
