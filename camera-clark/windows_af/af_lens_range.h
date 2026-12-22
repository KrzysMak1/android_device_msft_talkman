/* Physical lens (actuator DAC) range of THIS phone's rear module.
 *
 * The range differs a little between units: it is part of each module's
 * factory calibration (far limit .. near limit of the AF NVM block).  The
 * reference values below belong to the unit the code was first developed
 * on and are only the default until the real range is known:
 *   - the AF worker takes it from the parsed NVM it already loaded
 *     (talkman_af_range_set, after talkman_nvm_cal_valid) and then
 *     cross-checks it against the kernel's range (talkman_af_range_cross_check);
 *   - the camera HAL bridge reads the range the kernel actuator verified from
 *     the same module's NVM (/sys/module/msm_actuator/parameters/
 *     talkman_eaca_range, "far inf macro up_macro near source").
 * The userspace AF index (0..999, increasing toward infinity) is mapped
 * linearly onto [min,max]; for the reference range this is the original
 * 621 + 860 * (999 - index) / 999 mapping.
 *
 * min and max live in ONE 32-bit word (min<<16|max) so readers never see a
 * torn pair; every function below loads it exactly once.
 */
#ifndef TALKMAN_AF_LENS_RANGE_H
#define TALKMAN_AF_LENS_RANGE_H
#include <stdint.h>
#include <stdio.h>

#define TALKMAN_AF_REFERENCE_MIN 621u
#define TALKMAN_AF_REFERENCE_MAX 1481u
#define TALKMAN_AF_RANGE_PARAM "/sys/module/msm_actuator/parameters/talkman_eaca_range"

static uint32_t talkman_af_range_word=(TALKMAN_AF_REFERENCE_MIN<<16)|TALKMAN_AF_REFERENCE_MAX;

static inline void talkman_af_range_load(uint32_t *min,uint32_t *max){
 const uint32_t w=__atomic_load_n(&talkman_af_range_word,__ATOMIC_RELAXED);*min=w>>16;*max=w&0xffffu;
}
static inline uint32_t talkman_af_lens_min(void){uint32_t a,b;talkman_af_range_load(&a,&b);return a;}
static inline uint32_t talkman_af_lens_max(void){uint32_t a,b;talkman_af_range_load(&a,&b);return b;}
static inline uint32_t talkman_af_lens_span(void){uint32_t a,b;talkman_af_range_load(&a,&b);return b-a;}
static inline int talkman_af_dac_in_range(uint32_t dac){uint32_t a,b;talkman_af_range_load(&a,&b);return dac>=a&&dac<=b;}

static inline int talkman_af_range_valid(uint32_t min,uint32_t max){return min&&max<=2047u&&max>=min&&max-min>=128u;}

/* Accept only a plausible range (same limits as the NVM validator). */
static inline int talkman_af_range_set(uint32_t min,uint32_t max){
 if(!talkman_af_range_valid(min,max))return -1;
 __atomic_store_n(&talkman_af_range_word,(min<<16)|max,__ATOMIC_RELAXED);return 0;
}

/* Parse "far inf macro up_macro near source" as published by the kernel. */
static inline int talkman_af_range_parse_values(const char *text,uint32_t *min,uint32_t *max){
 unsigned far=0,inf=0,macro=0,up=0,near=0;
 if(!text||sscanf(text,"%u %u %u %u %u",&far,&inf,&macro,&up,&near)!=5)return -1;
 if(!(far<inf&&inf<macro&&macro<=near)||!talkman_af_range_valid(far,near))return -1;
 *min=far;*max=near;return 0;
}
static inline int talkman_af_range_parse(const char *text){
 uint32_t min,max;
 return talkman_af_range_parse_values(text,&min,&max)?-1:talkman_af_range_set(min,max);
}

/* Read the kernel-verified range without applying it. 0 ok, -1 unreadable/invalid. */
static inline int talkman_af_range_read_kernel(uint32_t *min,uint32_t *max){
 char text[96]={0};FILE *f=fopen(TALKMAN_AF_RANGE_PARAM,"re");if(!f)return -1;
 size_t n=fread(text,1,sizeof(text)-1,f);fclose(f);text[n]=0;
 return talkman_af_range_parse_values(text,min,max);
}

/* Camera HAL side: refresh from the kernel (cheap, once per AF start). */
static inline int talkman_af_range_refresh_from_kernel(void){
 uint32_t min,max;
 return talkman_af_range_read_kernel(&min,&max)?-1:talkman_af_range_set(min,max);
}

/* Worker side: is the range from this phone's parsed NVM the one the kernel
 * actuator verified from the module itself?  0 same, 1 different (min/max of
 * the kernel returned), -1 kernel range unavailable (cannot cross-check). */
static inline int talkman_af_range_cross_check(uint32_t nvm_min,uint32_t nvm_max,uint32_t *kernel_min,uint32_t *kernel_max){
 if(talkman_af_range_read_kernel(kernel_min,kernel_max))return -1;
 return *kernel_min==nvm_min&&*kernel_max==nvm_max?0:1;
}

static inline uint32_t talkman_af_range_dac_from_index(uint32_t index){
 uint32_t min,max;talkman_af_range_load(&min,&max);const uint32_t span=max-min;
 return min+(span*(999-index)+499)/999;
}
static inline uint32_t talkman_af_range_index_from_dac(uint32_t dac){
 uint32_t min,max;talkman_af_range_load(&min,&max);const uint32_t span=max-min;
 if(dac<min)dac=min;
 if(dac>max)dac=max;
 return 999-((dac-min)*999+span/2)/span;
}
/* Legacy 1000-step variants used by the non-native-mode bridge paths. */
static inline uint32_t talkman_af_range_dac_from_index_legacy(uint32_t index){
 uint32_t min,max;talkman_af_range_load(&min,&max);
 return min+(max-min)*(999-index)/1000u;
}
static inline int talkman_af_range_index_from_dac_legacy(uint32_t dac){
 uint32_t min,max;talkman_af_range_load(&min,&max);
 if(dac<min||dac>max)return -1;
 return 999-(int)(((dac-min)*1000u+(max-min)/2u)/(max-min));
}
#endif
