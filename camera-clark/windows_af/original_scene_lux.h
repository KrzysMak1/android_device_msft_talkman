#ifndef TALKMAN_ORIGINAL_SCENE_LUX_H
#define TALKMAN_ORIGINAL_SCENE_LUX_H
/* Original AWB's GLOBAL histogram/lux subpath, not its chromatic/region solver.
 * CDF channel means follow unmodified4ba9ac..4baa8e integer rounding. Original
 *4be27c evaluates lux with the original module's fixed aperture. Inputs must
 * describe real latest sensor exposure/gain; exact applied-frame association
 * is NOT implied by using this original arithmetic.
 */
struct original_scene_lux_result {
 uint32_t means[3];float mean,aperture,lux;uint32_t rounded,effective_exposure_us;
};
static int original_scene_lux(const uint32_t cdf[3][256],uint32_t exposure,
 struct original_scene_lux_result *out){
 memset(out,0,sizeof(*out));
 if(!exposure||exposure>0x7fffffffu||!awb||*(uint8_t *)(awb+0x368)!=1)return 1;
 uintptr_t table=*(uintptr_t *)(awb+0x364);if(!table)return 2;
 float aperture=(float)*(uint16_t *)table*0.01f;
 if(!isfinite(aperture)||aperture<.1f||aperture>32.f)return 3;
 for(unsigned c=0;c<3;++c){
  uint32_t sum=0,previous=0;
  for(unsigned i=0;i<256;++i){
   uint32_t current=cdf[c][i];if(current<previous||current>0x300000u)return 4;
   sum+=i*(current-previous);previous=current;
  }
  if(!previous)return 5;
  out->means[c]=(sum+(previous>>1))/previous;
 }
 out->mean=((float)out->means[0]+(float)out->means[1]+(float)out->means[2])/3.f;
 uint32_t debug[0x1780/4]={0};
 typedef void (__attribute__((pcs("aapcs-vfp"))) *lux_fn)(uintptr_t,float,int32_t,float,uintptr_t);
 FN(lux_fn,0x4be27c)((uintptr_t)&out->lux,aperture,(int32_t)exposure,out->mean,(uintptr_t)debug);
 if(!isfinite(out->lux)||out->lux<0||out->lux>2147483000.f)return 6;
 out->aperture=aperture;out->effective_exposure_us=exposure;
 out->rounded=(uint32_t)(out->lux+.5f);return 0;
}
#endif
