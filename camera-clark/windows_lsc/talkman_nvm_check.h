/* Structural validation of a phone's own parsed EACA/Windows NVM image.
 *
 * Every Lumia 950 carries its own factory calibration.  The camera workers
 * used to accept only one byte-exact image (a hash of the development
 * unit's file).  They now accept any parsed NVM whose structure is
 * internally consistent; nothing here is compared with another unit's data.
 *
 * Parsed-NVM layout (output of the Windows parser 0x4192D4, little endian):
 *   +0x00..0xB7  188-byte header
 *   +0x10        horizontal AF series: u16 base, u16 delta[9]
 *   +0x24        upward AF series, +0x38 downward AF series (same shape)
 *   +0x54/56/58  u16 availability bitmasks of the three series
 *   +0x80 u16    number of 8-byte binary-directory records (0 on the front)
 *   +0x84, +0x88 u32 raw-NVM checksum as stored / as calculated (must agree)
 *   +0x9C u32    total size of the parsed image (must equal the file size)
 *   +0xB6 u16    directory offset (records of offset,type,length,reserved)
 * AF positions are cumulative 16-bit actuator codes; availability bit k
 * marks position k (0 far limit, 3 infinity, 6 macro, 8 near limit).
 */
#ifndef TALKMAN_NVM_CHECK_H
#define TALKMAN_NVM_CHECK_H
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define TALKMAN_NVM_HEADER_BYTES 0xb8u
#define TALKMAN_NVM_MIN_BYTES 188u	/* Windows size-calculator bounds */
#define TALKMAN_NVM_MAX_BYTES 8192u
#define TALKMAN_NVM_DAC_LIMIT 2047u
#define TALKMAN_NVM_MIN_SPAN 128u
#define TALKMAN_NVM_MIN_GAP 16u

/* Reasons returned (0 = valid). */
enum {
 TALKMAN_NVM_OK=0, TALKMAN_NVM_BAD_SIZE=1, TALKMAN_NVM_BAD_LENGTH_FIELD=2,
 TALKMAN_NVM_BAD_CHECKSUM=3, TALKMAN_NVM_BAD_DIRECTORY=4, TALKMAN_NVM_BAD_AF=5,
};

struct talkman_nvm_info {
 uint32_t size,checksum,fnv;
 unsigned directory_records;
 int has_af;
 uint16_t cal[5];	/* far, infinity, macro, upward macro, near */
};

static inline uint32_t talkman_nvm_fnv(const uint8_t *b,size_t n){
 uint32_t h=2166136261u;for(size_t i=0;i<n;++i)h=(h^b[i])*16777619u;return h;
}
static inline uint32_t talkman_nvm_le16(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8;}
static inline uint32_t talkman_nvm_le32(const uint8_t *p){return talkman_nvm_le16(p)|talkman_nvm_le16(p+2)<<16;}

/* Ordered, plausible endpoints: far < infinity < macro <= near, all inside
 * the actuator code range, with a usable travel. cal = far,inf,macro,upmacro,near */
static inline int talkman_nvm_cal_valid(const uint16_t cal[5]){
 const unsigned far=cal[0],inf=cal[1],macro=cal[2],upm=cal[3],near=cal[4];
 return far&&near<=TALKMAN_NVM_DAC_LIMIT&&
  far+TALKMAN_NVM_MIN_GAP<=inf&&inf+TALKMAN_NVM_MIN_GAP<=macro&&
  macro<=near&&near-far>=TALKMAN_NVM_MIN_SPAN&&upm>=far&&upm<=near;
}

/* AF endpoints from the header series; returns 0 on success. */
static inline int talkman_nvm_af_endpoints(const uint8_t *b,uint16_t cal[5]){
 static const unsigned base[3]={0x10,0x24,0x38},avail[3]={0x54,0x56,0x58};
 uint32_t pos[3][10],have[3];	/* 32-bit: a bogus delta chain must not wrap */
 for(unsigned s=0;s<3;++s){
  pos[s][0]=talkman_nvm_le16(b+base[s]);have[s]=talkman_nvm_le16(b+avail[s]);
  for(unsigned i=0;i<9;++i)pos[s][i+1]=pos[s][i]+talkman_nvm_le16(b+base[s]+2+2*i);
 }
 /* series 0 horizontal, 1 upward, 2 downward; same endpoint choice as stock */
 uint32_t pick[5]={0};
 #define TALKMAN_NVM_PICK(dst,bit,...) do{int _f=0;const unsigned _s[]={__VA_ARGS__}; \
   for(unsigned _i=0;_i<sizeof(_s)/sizeof(_s[0])&&!_f;++_i)if(have[_s[_i]]&(1u<<(bit))){dst=pos[_s[_i]][bit];_f=1;} \
   if(!_f)return -1;}while(0)
 TALKMAN_NVM_PICK(pick[0],0,2,0,1);
 TALKMAN_NVM_PICK(pick[1],3,0);
 TALKMAN_NVM_PICK(pick[2],6,0);
 TALKMAN_NVM_PICK(pick[4],8,1,0,2);
 pick[3]=(have[1]&(1u<<6))?pos[1][6]:pick[2];
 for(unsigned i=0;i<5;++i){if(pick[i]>TALKMAN_NVM_DAC_LIMIT)return -1;cal[i]=(uint16_t)pick[i];}
 #undef TALKMAN_NVM_PICK
 return talkman_nvm_cal_valid(cal)?0:-1;
}

/* Validate a parsed NVM image.  `front` selects the front module, which has
 * no autofocus data and no binary directory.  Returns TALKMAN_NVM_OK or the
 * first failing reason; info (optional) is filled for a valid image. */
static inline int talkman_nvm_validate(const uint8_t *b,size_t n,int front,struct talkman_nvm_info *info){
 if(!b||n<TALKMAN_NVM_MIN_BYTES||n>TALKMAN_NVM_MAX_BYTES)return TALKMAN_NVM_BAD_SIZE;
 if(talkman_nvm_le32(b+0x9c)!=n)return TALKMAN_NVM_BAD_LENGTH_FIELD;
 uint32_t stored=talkman_nvm_le32(b+0x84),calculated=talkman_nvm_le32(b+0x88);
 if(!stored||stored!=calculated||stored>0xffffu)return TALKMAN_NVM_BAD_CHECKSUM;
 unsigned count=talkman_nvm_le16(b+0x80);size_t dir=talkman_nvm_le16(b+0xb6);
 if(!count){if(dir)return TALKMAN_NVM_BAD_DIRECTORY;}
 else{
  if(dir<TALKMAN_NVM_HEADER_BYTES||dir>n||count>(n-dir)/8)return TALKMAN_NVM_BAD_DIRECTORY;
  for(unsigned i=0;i<count;++i){
   const uint8_t *e=b+dir+8u*i;size_t rest=n-(size_t)(e-b),off=talkman_nvm_le16(e),len=talkman_nvm_le16(e+4);
   if(off<8u*(count-i)||off>rest||len>rest-off)return TALKMAN_NVM_BAD_DIRECTORY;
  }
 }
 uint16_t cal[5]={0};
 if(!front&&talkman_nvm_af_endpoints(b,cal))return TALKMAN_NVM_BAD_AF;
 if(info){
  info->size=(uint32_t)n;info->checksum=stored;info->fnv=talkman_nvm_fnv(b,n);
  info->directory_records=count;info->has_af=!front;
  for(unsigned i=0;i<5;++i)info->cal[i]=cal[i];
 }
 return TALKMAN_NVM_OK;
}

/* Read a whole regular file (bounded) into a malloc'd buffer and validate it.
 * Returns the buffer (caller frees) or NULL; *reason receives the verdict. */
static inline void *talkman_nvm_load(const char *path,int front,size_t *size,struct talkman_nvm_info *info,int *reason){
 int why=TALKMAN_NVM_BAD_SIZE;uint8_t *buf=NULL;
 int fd=path?open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK):-1;
 if(fd>=0){
  struct stat st;
  if(!fstat(fd,&st)&&S_ISREG(st.st_mode)&&st.st_size>=(off_t)TALKMAN_NVM_MIN_BYTES&&st.st_size<=(off_t)TALKMAN_NVM_MAX_BYTES){
   size_t want=(size_t)st.st_size,got=0;buf=(uint8_t *)malloc(want);
   while(buf&&got<want){ssize_t r=read(fd,buf+got,want-got);if(r<0&&errno==EINTR)continue;if(r<=0)break;got+=(size_t)r;}
   uint8_t extra;
   if(!buf||got!=want||read(fd,&extra,1)!=0){free(buf);buf=NULL;}
   else{why=talkman_nvm_validate(buf,want,front,info);if(why){free(buf);buf=NULL;}else if(size)*size=want;}
  }
  close(fd);
 }
 if(reason)*reason=buf?TALKMAN_NVM_OK:why;
 return buf;
}
/* Convenience: valid file? (no buffer kept) */
static inline int talkman_nvm_file_valid(const char *path,int front){
 void *b=talkman_nvm_load(path,front,NULL,NULL,NULL);int ok=b!=NULL;free(b);return ok;
}
#endif
