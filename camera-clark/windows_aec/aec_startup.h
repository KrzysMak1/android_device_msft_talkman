/* Native startup exposure, derived from the loaded sensor's real register
 * tables. This feeds the ordinary sensor init/exposure programming path;
 * it never fabricates SENSOR_EXPOSURE_TIME or SENSOR_SENSITIVITY metadata. */
#ifndef TALKMAN_AEC_STARTUP_H
#define TALKMAN_AEC_STARTUP_H
#include <stdint.h>
#include <string.h>
#include "../sensors/imx230_long_exposure/clark_sensor_abi.h"
#include "front_start.h"

static uint32_t aec_start_word(const void *p,unsigned offset){
 uint32_t v;memcpy(&v,(const uint8_t*)p+offset,4);return v;
}
static int aec_start_regs(const struct ducati_setting *s,uint8_t values[12],unsigned *mask){
 if(!s||s->addr_type!=2||s->data_type!=1||s->size>12000||(!s->regs&&s->size))return 0;
 for(unsigned i=0;i<s->size;i++){
  unsigned address=s->regs[i].address,index=12;
  if(address>=0x202&&address<=0x205)index=address-0x202;
  else if(address>=0x20e&&address<=0x215)index=address - 0x20e + 4;
  if(index<12){if(s->regs[i].value>255)return 0;values[index]=s->regs[i].value;*mask|=1u<<index;}
 }
 return 1;
}
static int aec_start_program(const struct ducati_sensor_lib *lib,const void *ctx,
                            uint32_t *coarse,float *gain){
 if(!lib||!ctx||!coarse||!gain||lib->slave.camera_id!=1||lib->slave.id_value!=0x2140||
    !lib->init.count||lib->init.count>10||!lib->modes.count||lib->modes.count>10||
    lib->resolutions.count!=lib->modes.count||!lib->exposure.calculate)return 0;
 unsigned matched=0;uint32_t found=0;
 for(unsigned mode=0;mode<lib->modes.count;mode++){
  const struct ducati_mode_info *m=lib->modes.mode+mode;
  if(m->line_length!=aec_start_word(ctx,0x43b0)||m->vt_clock!=aec_start_word(ctx,0x43ac)||
     m->frame_length!=aec_start_word(ctx,0x4398))continue;
  uint8_t values[12]={0};unsigned mask=0;
  for(unsigned i=0;i<lib->init.count;i++)if(!aec_start_regs(lib->init.setting+i,values,&mask))return 0;
  if(!aec_start_regs(lib->resolutions.setting+mode,values,&mask)||mask!=0xfff)return 0;
  /* The pinned front init actually programs unity SMIA AG/DG. Reject a
   * different table rather than assuming an inverse gain curve for it. */
  if(values[2]||values[3])return 0;
  for(unsigned i=4;i<12;i+=2)if(values[i]!=1||values[i+1])return 0;
  uint32_t lines=((uint32_t)values[0]<<8)|values[1];
  if(!lines||m->frame_length<=lib->exposure_addresses.margin||
     lines>m->frame_length-lib->exposure_addresses.margin)return 0;
  struct ducati_exposure e={0};
  if(lib->exposure.calculate(1.f,lines,&e)||e.register_gain||e.line_count!=lines||
     e.sensor_digital_gain!=256||e.sensor_real_gain!=1.f||
     e.sensor_real_digital_gain!=1.f||e.digital_gain!=1.f)return 0;
  if(matched&&found!=lines)return 0;
  found=lines;matched++;
 }
 if(!matched)return 0;
 *coarse=found;*gain=1.f;return 1;
}
static int aec_start_apply_seed(const void *ctx,void *out,const struct ducati_sensor_lib *lib,int windows_seed){
 if(!ctx||!out||aec_start_word(ctx,0)!=2||((const uint8_t*)ctx)[0x9644]||
    aec_start_word(ctx,0x12e4)||aec_start_word(ctx,0x12e8)||
    aec_start_word(out,0)!=10||aec_start_word(out,0x3c)!=1)return 0;
 for(unsigned i=0;i<3;i++)if(aec_start_word(out,0xc+4*i)||aec_start_word(out,0x20+4*i))return 0;
 uint32_t lines;float gain;
 if(!aec_start_program(lib,ctx,&lines,&gain))return 0;
 if(windows_seed){
  uint32_t seed=talkman_front_start_lines(aec_start_word(ctx,0x43b0),aec_start_word(ctx,0x43ac),
    aec_start_word(ctx,0x4398),lib->exposure_addresses.margin);
  if(seed){lines=seed;windows_seed=2;}
 }
 memcpy((uint8_t*)out+0xc,&gain,4);memcpy((uint8_t*)out+0x20,&lines,4);
 return windows_seed==2?2:1;
}
static inline int aec_start_apply(const void *ctx,void *out,const struct ducati_sensor_lib *lib){
 return aec_start_apply_seed(ctx,out,lib,0);
}
#endif
