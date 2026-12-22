/* Original Lumia950 rear DNG profile; generated from unmodified Windows
 * encoder output and the matching DCC/NVM. No donor forward matrix.
 * Black level and RAW pixels are deliberately outside this metadata adapter.
 *
 * The matrices below were measured on one unit and are used as the default
 * profile of every unit: the Windows encoder output is dominated by the
 * stock DCC (identical on all units), and a per-unit recomputation from the
 * unit's NVM is not implemented (stage 2).  The gate therefore only checks
 * that the stock DCC and a structurally valid NVM of this phone are present.
 */
#ifndef TALKMAN_DNG_PROFILE_H
#define TALKMAN_DNG_PROFILE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include "../../windows_lsc/talkman_nvm_check.h"
struct talkman_dng_rational {int32_t numerator,denominator;};
struct talkman_dng_profile {uint8_t illuminant[2];struct talkman_dng_rational color[2][9],calibration[2][9];};
/* Stock DCC SHA256 6fcbdf9d37893224bf864bb16979f631a919cfad97a809788e0da8a161a4d988.
 * Measured on one unit; default for all units. */
static const struct talkman_dng_profile talkman_owner_dng_profile = {{17,21},{{{13534,10000},{-6400,10000},{981,10000},{-2048,10000},{9491,10000},{3123,10000},{791,10000},{727,10000},{6376,10000}},{{10652,10000},{-2816,10000},{-768,10000},{-4096,10000},{12428,10000},{1901,10000},{-512,10000},{2758,10000},{7100,10000}}},{{{9210,10000},{0,10000},{0,10000},{0,10000},{12160,10000},{0,10000},{0,10000},{0,10000},{11107,10000}},{{9113,10000},{0,10000},{0,10000},{0,10000},{12149,10000},{0,10000},{0,10000},{0,10000},{11253,10000}}}};
static bool talkman_dng_file_fingerprint(const char *path,size_t expected_bytes,uint32_t expected){
 if(!path)return false;
 int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
 if(fd<0)return false;
 struct stat st;
 if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<0||(uint64_t)st.st_size!=expected_bytes){
  close(fd);return false;
 }
 uint32_t hash=2166136261u;size_t bytes=0;uint8_t data[512];bool good=true;
 for(;;){ssize_t n=read(fd,data,sizeof(data));if(n<0){if(errno==EINTR)continue;good=false;break;}if(!n)break;
  if((size_t)n>expected_bytes-bytes){good=false;break;}bytes+=(size_t)n;
  for(ssize_t i=0;i<n;i++){hash^=data[i];hash*=16777619u;}
 }
 if(close(fd))good=false;
 return good&&bytes==expected_bytes&&hash==expected;
}
/* Shared with the NoiseProfile.  DCC: stock Windows file, fixed hash.
 * NVM: this phone's own parsed NVM, accepted when structurally valid. */
static inline bool talkman_rear_calibration_matches(const char *dcc,const char *nvm){
 return talkman_dng_file_fingerprint(dcc,1721992,0x4eda2c79u)&&
        talkman_nvm_file_valid(nvm,0);
}
static bool talkman_load_owner_dng_profile(unsigned camera,int enabled,const char *dcc,const char *nvm,struct talkman_dng_profile *out){
 if(!out)return false;
 memset(out,0,sizeof(*out));
 if(camera!=0||enabled!=1)return false;
 if(!talkman_rear_calibration_matches(dcc,nvm))return false;
 *out=talkman_owner_dng_profile;return true;
}
/* LDP1 wire: magic[4], LE32 size=304, LE32 schema=1, illuminants[2],
 * reserved[2]=0, then CM1/CM2/CC1/CC2, each nine LE32 signed rational pairs.
 * Separate vendor metadata preserves Android's mandatory public matrices. */
#define TALKMAN_DNG_PROFILE_WIRE_SIZE 304u
static void talkman_dng_put_u32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static void talkman_dng_encode_profile(const struct talkman_dng_profile *p,uint8_t out[TALKMAN_DNG_PROFILE_WIRE_SIZE]){
 memset(out,0,TALKMAN_DNG_PROFILE_WIRE_SIZE);memcpy(out,"LDP1",4);
 talkman_dng_put_u32(out+4,TALKMAN_DNG_PROFILE_WIRE_SIZE);talkman_dng_put_u32(out+8,1);
 out[12]=p->illuminant[0];out[13]=p->illuminant[1];size_t at=16;
 for(unsigned kind=0;kind<2;kind++)for(unsigned light=0;light<2;light++)for(unsigned i=0;i<9;i++){
  const struct talkman_dng_rational *r=kind?&p->calibration[light][i]:&p->color[light][i];
  talkman_dng_put_u32(out+at,(uint32_t)r->numerator);talkman_dng_put_u32(out+at+4,(uint32_t)r->denominator);at+=8;
 }
}
#endif
