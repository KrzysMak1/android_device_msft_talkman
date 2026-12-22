/* Original NIPS autofocus, isolated from hardware and from the camera daemon.
 * This adapter never opens the camera or actuator and never invents lens feedback.
 * Callers must supply the frame-associated physical DAC, completion flag, actual
 * full measurements and the original-format remaining frame inputs.
 * 18x14 is capacity/bootstrap, not a fixed Windows geometry: 48b9d8 can
 * request another grid, and production must follow that per-frame output.
 */
#ifndef TALKMAN_ORIGINAL_AF_ENGINE_H
#define TALKMAN_ORIGINAL_AF_ENGINE_H
#include "native_af_abi.h"
#include "af_pdaf.h"
#include "af_lens_range.h"
#include <android/log.h>
#include "../windows_lsc/talkman_nvm_check.h"
#include <string.h>
struct original_af_engine {
 uintptr_t adapter,settings,statistics,aec,tuning,rgb_statistics;
 uint32_t lens[4];
 uint16_t pd_slopes[AF_PD_CLARK_SLOPES];
 int pd_calibrated;
 unsigned pd_report_count;
};
typedef uintptr_t (*af_f2)(uintptr_t,uintptr_t);
static int original_af_construct(struct original_af_engine *e) {
 /* This phone's own rear NVM: structural validation, not a pinned hash.
  * The DCC is the stock Windows file and keeps its integrity hash. */
 size_t nvm_bytes=0;
 void *nvm=talkman_nvm_load("/data/vendor/camera/windows-owner-parsed-nvm.bin",0,&nvm_bytes,NULL,NULL);
 void *dcc=read_file("/vendor/etc/camera/windows-rear.dcc",DCC_SIZE);
 if(!nvm||!dcc||fnv(dcc,DCC_SIZE)!=DCC_FNV)return 1;
 e->pd_calibrated=!af_pd_eaca_slopes(e->pd_slopes,nvm,nvm_bytes);
 uintptr_t wrapper=FN(f0,0x456c88)();if(!wrapper)return 2;
 uintptr_t parser=*(uint32_t *)(wrapper+4);
 if(FN(f4,0x49b348)(parser,(uintptr_t)dcc,DCC_SIZE,0))return 3;
 uintptr_t tuning=FN(f5,0x482848)(get_block(parser,6),get_block(parser,0x21),(uintptr_t)nvm,0,0);
 if(!tuning)return 4;
 const uint16_t *cal=(const uint16_t *)(tuning+0x1f8+74);
 /* far,infinity,macro,upward macro,near of THIS module: ordered and in the
  * actuator range; they also define the lens range used by the AF checks. */
 if(!talkman_nvm_cal_valid(cal)||talkman_af_range_set(cal[0],cal[4]))return 5;
 /* Second, independent source: the range the kernel actuator verified from the
  * module's own NVM.  A different range means the parsed NVM on /data does not
  * belong to this phone's module (stale or copied): safest is to refuse AF
  * math here, so the HAL keeps native AF, rather than move the lens with
  * calibration of another unit. */
 {uint32_t kernel_min=0,kernel_max=0;
  const int check=talkman_af_range_cross_check(cal[0],cal[4],&kernel_min,&kernel_max);
  if(check>0){
   __android_log_print(ANDROID_LOG_ERROR,"TalkmanWindowsAF","LENS_RANGE_MISMATCH parsed_nvm=%u..%u kernel=%u..%u: AF worker disabled, native AF stays",
    (unsigned)cal[0],(unsigned)cal[4],kernel_min,kernel_max);
   return 10;
  }
  if(check<0)__android_log_print(ANDROID_LOG_WARN,"TalkmanWindowsAF","LENS_RANGE kernel range unreadable; parsed_nvm=%u..%u not cross-checked",(unsigned)cal[0],(unsigned)cal[4]);}
 uint32_t lens[4]={0x5e8a98,(uint32_t)cal[0]|(uint32_t)cal[1]<<16,
                  (uint32_t)cal[2]|(uint32_t)cal[4]<<16,0};
 e->tuning=tuning;memcpy(e->lens,lens,sizeof(lens));
 e->adapter=(uintptr_t)calloc(1,0xdc);if(!e->adapter)return 6;
 if(FN(f3,0x48b200)(e->adapter,tuning+0x1f8,(uintptr_t)lens)!=e->adapter||
    FN(f1,0x48b310)(e->adapter))return 7;
 e->settings=(uintptr_t)calloc(1,0x3ac);if(!e->settings)return 8;
 FN(f1,0x48c71c)(e->settings);
 e->statistics=FN(f0,0x490ab4)();e->aec=FN(f3,0x488524)(tuning+4,0,0);
 return e->statistics&&e->aec?0:9;
}
/* Gr and Gb must stay separate: original 4b6318 combines and normalizes them.
 * Native payload order is R,B,Gr,Gb; original slots are R,G,Gr,Gb,B.
 */
static int original_af_bind_bf(struct original_af_engine *e,
 const struct talkman_bf_frame *bf,uint32_t pixels,uint32_t physical,int busy) {
 if(!e||!e->adapter||!bf||bf->h<1||bf->h>18||bf->v<1||bf->v>14||!bf->config_id||
    !pixels||pixels>5344u*3744u||!talkman_af_dac_in_range(physical)||(busy!=0&&busy!=1))return 1;
 const unsigned slots[4]={0,4,2,3};
 uintptr_t s=e->statistics;
 *(uint8_t *)(s+0x2e4)=1;*(uint32_t *)(s+0x29c)=pixels;*(uint8_t *)(s+0x2a0)=(uint8_t)(bf->h*bf->v);
 *(uint32_t *)(s+0x2dc)=physical;*(uint8_t *)(s+0x2e0)=(uint8_t)busy;
 for(unsigned c=0;c<4;++c){
  *(uintptr_t *)(s+0x2a4+slots[c]*8)=(uintptr_t)bf->sum[c];
  *(uintptr_t *)(s+0x2a8+slots[c]*8)=(uintptr_t)bf->sharp[c];
  *(uint8_t *)(s+0x314+slots[c])=1;
 }
 *(uint8_t *)(s+0x315)=0; /* no fabricated combined green */
 return 0;
}
static inline int original_af_normalized(struct original_af_engine *e,
 uint32_t sums[252],uint32_t fv[252]) {
 uintptr_t input=FN(f1,0x4943e8)(e->statistics),s=*(uintptr_t *)(e->adapter+8);
 FN(af_f2,0x4b6318)(s,input+4);
 if(!*(uint8_t *)(s+0x14))return 1;
 memcpy(sums,*(const void **)(*(uintptr_t *)(s+4)+0x38),252*4);
 memcpy(fv,*(const void **)(*(uintptr_t *)(s+8)+0x38),252*4);
 return 0;
}
#endif
