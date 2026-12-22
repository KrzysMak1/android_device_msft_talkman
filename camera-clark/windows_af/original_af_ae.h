#ifndef TALKMAN_ORIGINAL_AF_AE_H
#define TALKMAN_ORIGINAL_AF_AE_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
#include "../windows_aec/physical_timing.h"
/* Exact CResults+1930 layout. Original4526a8..4526e6 copies these typed
 * fields from its AE result. Original48efa4 supplies the first word from
 * AWB's rounded LuxLevelFloat; it is NOT FPS or native Qualcomm lux_idx.
 * Names confirmed against original447420 R.AEC serialization.
 */
struct original_af_ae {
 uint32_t lux_level,exposure_us;
 uint16_t analog_gain_q8;uint8_t converged,pad0b;
 int16_t distance_from_target;uint8_t auxiliary0e,pad0f;
 uint32_t flash_state;
};
_Static_assert(sizeof(struct original_af_ae)==20,"original AF AE block");
_Static_assert(offsetof(struct original_af_ae,converged)==10,"original AE converged byte");
_Static_assert(offsetof(struct original_af_ae,distance_from_target)==12,"original AE distance int16");
struct af_native_aec {uint64_t time;uint32_t exposure_us,total_gain_q8;uint8_t converged;};
#define AF_AE_EXPOSURE 1u
#define AF_AE_CONVERGED 2u
#define AF_AE_ANALOG_GAIN 4u
static int af_native_aec_update(struct af_native_aec *out,unsigned settled,float seconds,float gain,uint64_t time){
 if(settled>1||!time||!isfinite(seconds)||seconds<=0||seconds>32||!isfinite(gain)||gain<1||gain>256)return 1;
 double microseconds=(double)seconds*1000000.0;
 if(microseconds<.5||microseconds>32000000.0)return 2;
 out->time=time;out->exposure_us=(uint32_t)(microseconds+.5);
 out->total_gain_q8=(uint32_t)(gain*256.f+.5f);out->converged=(uint8_t)settled;return 0;
}
static unsigned af_native_aec_pack(const struct af_native_aec *sample,uint64_t now,const struct talkman_gain_snapshot *gain,struct original_af_ae *out){
 /* The untouched constructor values are explicit unavailable fields. In
  * particular native lux_idx is never presented as a physical lux reading.
  * Native AEC reports requested/latest settings, not guaranteed sensor-applied
  * parameters of this exposure. Preserve that distinction in diagnostics.
  */
 *out=(struct original_af_ae){.lux_level=300};
 if(!sample->time||now<sample->time||now-sample->time>200000u)return 0;
 out->exposure_us=sample->exposure_us;out->converged=sample->converged;
 unsigned mask=AF_AE_EXPOSURE|AF_AE_CONVERGED;
 /* Components come from the unchanged sensor calculator/register program,
  * with the same original request in Q8. Their product is quantized by sensor
  * register precision, so is not an identity for the requested total gain.
  * No claim of hardware acknowledgement or exact exposure frame is made.
  */
 if(gain&&gain->version==1&&gain->lines&&gain->monotonic_us&&now>=gain->monotonic_us&&now-gain->monotonic_us<=200000u&&
    gain->analog_q8>=256&&gain->analog_q8<=2048&&gain->digital_q8>=256&&gain->digital_q8<=65535&&gain->requested_q8==sample->total_gain_q8){
  out->analog_gain_q8=(uint16_t)gain->analog_q8;mask|=AF_AE_ANALOG_GAIN;
 }
 return mask;
}
static inline unsigned af_native_aec_pack_physical(const struct af_native_aec *sample,
 uint64_t start,uint64_t now,const struct talkman_gain_snapshot *gain,
 const struct talkman_aec_timing *timing,struct original_af_ae *out,int *physical_used){
 if(physical_used)*physical_used=0;
 unsigned mask=af_native_aec_pack(sample,now,gain,out);uint32_t us;
 /* A fixed register program need not be rewritten every200ms. A fresh native
  * AEC context must still confirm its exact lines and request, in the current
  * rear sensor session. Do not refresh/fabricate the register-program time. */
 if(!mask||!start||!gain||gain->version!=1||gain->reserved||
    gain->monotonic_us<start||gain->monotonic_us>now||
    gain->requested_q8!=sample->total_gain_q8||gain->analog_q8<256||
    gain->analog_q8>2048||gain->digital_q8<256||gain->digital_q8>65535||
    talkman_timing_exposure(timing,0,start,now,gain->lines,&us))return mask;
 out->exposure_us=us;out->analog_gain_q8=(uint16_t)gain->analog_q8;
 if(physical_used)*physical_used=1;
 return mask|AF_AE_ANALOG_GAIN;
}
#endif
