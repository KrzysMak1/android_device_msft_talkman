#ifndef TALKMAN_ORIGINAL_HISTOGRAM_ENGINE_H
#define TALKMAN_ORIGINAL_HISTOGRAM_ENGINE_H
#include "original_ae_analysis.h"
#include "original_histogram_protocol.h"
#include "../windows_lsc/talkman_nvm_check.h"
/* Original global histogram analysis subpath. This deliberately does not
 * claim Windows spatial/face metering, complete AEC or optical equivalence.
 * Real ISP44 R,B,Gr,Gb counts enter the real CStatistics normalizer; original
 * AEC combines RGB CDFs with explicit white balance before original analysis.
 */
struct original_histogram_engine {uintptr_t statistics,aec;};
struct original_histogram_result {
 uint32_t status;
 struct original_ae_analysis analysis;
 uint32_t cdf[3][256];
 uint32_t combined_cdf[256];
};
static int original_histogram_construct(struct original_histogram_engine *e) {
 size_t n=0;
 /* This phone's own NVM: structural validation (talkman_nvm_check.h). */
 void *nvm=talkman_nvm_load(front_mode?"/data/vendor/camera/windows-owner-front-parsed-nvm.bin":"/data/vendor/camera/windows-owner-parsed-nvm.bin",front_mode,&n,NULL,NULL);
 if(!nvm)return 1;
 uintptr_t wrapper=FN(f0,0x456c88)();if(!wrapper)return 2;
 uintptr_t parser=*(uintptr_t *)(wrapper+4);
 size_t dn=front_mode?FRONT_DCC_SIZE:DCC_SIZE;
 void *dcc=read_file(front_mode?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc",dn);
 if(!dcc||fnv(dcc,dn)!=(front_mode?FRONT_DCC_FNV:DCC_FNV)||FN(f4,0x49b348)(parser,(uintptr_t)dcc,dn,0))return 3;
 uintptr_t t=FN(f5,0x482848)(get_block(parser,6),get_block(parser,0x21),(uintptr_t)nvm,0,0);
 if(!t)return 4;
 e->statistics=FN(f0,0x490ab4)();e->aec=FN(f3,0x488524)(t+4,0,0);
 return !e->statistics||!e->aec?5:0;
}
static int original_histogram_frame(struct original_histogram_engine *e,
 const struct original_histogram_request *q,struct original_histogram_result *r) {
 if(q->response_red<32||q->response_red>512||q->response_blue<32||q->response_blue>512)return 1;
 for(unsigned c=0;c<4;++c){uint64_t sum=0;for(unsigned i=0;i<256;++i){
  /* The real parser uses23bits; two VFE stripes can contribute to one bin. */
  if(q->bins[c][i]>0xfffffeu)return 2;sum+=q->bins[c][i];
 }if(!sum||sum>5344u*3744u)return 3;}
 uint32_t descriptor[0xc0/4]={0};
 descriptor[0x94/4]=1;descriptor[0x98/4]=256;descriptor[0xb0/4]=1;
 descriptor[0x9c/4]=(uintptr_t)q->bins[0]; /* R */
 descriptor[0xa4/4]=(uintptr_t)q->bins[2]; /* Gr */
 descriptor[0xa8/4]=(uintptr_t)q->bins[3]; /* Gb */
 descriptor[0xac/4]=(uintptr_t)q->bins[1]; /* B */
 if(FN(f3,0x493a2c)(e->statistics,(uintptr_t)descriptor,0)!=1)return 4;
 uintptr_t c=*(uintptr_t *)(e->aec+8);
 for(unsigned i=0;i<3;++i){
  uintptr_t a=*(uintptr_t *)(e->statistics+0xd0+i*4);
  memcpy(r->cdf[i],(const void *)a,1024);*(uintptr_t *)(c+0xec+i*4)=a;
 }
 *(uint16_t *)(c+0xfc)=256;
 int16_t gains[3]={0};
 FN(f6,0x4ba768)(q->response_red,q->response_blue,0,(uintptr_t)&gains[0],(uintptr_t)&gains[1],(uintptr_t)&gains[2]);
 *(uint16_t *)(c+0x21c)=1;*(uint16_t *)(c+0x21e)=1;
 memcpy((void *)(c+0x222),gains,6);
 uint32_t *counts=*(uint32_t **)(c+0x378),*global=*(uint32_t **)(c+0x374);
 FN(f4,0x4ad930)((uintptr_t)counts,256,c+0x21c,c+0xec);
 for(unsigned i=1;i<256;++i)counts[i]+=counts[i-1];
 if(!counts[255]||counts[255]>0x300000u)return 5;
 /* Explicit whole-frame histogram domain. Windows' additional BG/ROI
  * histogram weighting is NOT represented by this subpath or invented.
  * Both original function inputs receive the measured global CDF.
  */
 memcpy(global,counts,1024);memcpy(r->combined_cdf,counts,1024);
 *(uint8_t *)(c+0x4c+0xb8)=0;*(uint8_t *)(c+0x4c+0xc4)=0;
 uintptr_t tune=*(uintptr_t *)(c+0x2d8);
 typedef uintptr_t (*h_f9)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
 FN(h_f9,0x4ae0dc)(c,c+0x2e8,c+0x448,c+0x2dc,c+0x374,c+0x4c,0,0,*(uintptr_t *)(tune+8));
 memcpy(&r->analysis,(const void *)(c+0x51c),sizeof(r->analysis));
 for(unsigned i=0;i<35;++i)if(!isfinite(r->analysis.statistics[i]))return 6;
 return r->analysis.valid==1?0:7;
}
#endif
