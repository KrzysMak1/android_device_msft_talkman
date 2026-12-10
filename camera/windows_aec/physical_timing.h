#ifndef TALKMAN_AEC_PHYSICAL_TIMING_H
#define TALKMAN_AEC_PHYSICAL_TIMING_H
#include <stdint.h>
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
/* Native active-mode clocks plus the latest register PROGRAM construction.
 * This is not an I2C acknowledgement or an exposure-applied frame tag. */
struct talkman_aec_timing {
 uint32_t version,profile,frame,lines,line_length,vt_clock,frame_length,reserved;
 uint64_t monotonic_us;
};
_Static_assert(sizeof(struct talkman_aec_timing)==40,"AEC timing v1");
int talkman_aec_timing_v1(unsigned profile,uint64_t start,uint64_t now,unsigned lines,
 struct talkman_aec_timing *out);
int talkman_aec_mode_v1(unsigned profile,uint64_t start,uint64_t now,
 struct talkman_aec_timing *out);
void talkman_aec_mode_event_v1(void *ctx,unsigned operation);
void talkman_aec_mode_close_v1(void *ctx);
static inline int talkman_timing_mode_valid(unsigned profile,unsigned ll,unsigned vt,unsigned fl){
 if(profile==0&&ll==6024)
  return (vt==600000000u&&(fl==4150||fl==3320||fl==842))||
         (vt==360000000u&&fl==4200)||(vt==561000000u&&fl==3104);
 if(profile==1&&ll==2750)
  return (vt==99840000u&&(fl==2084||fl==1211))||
         (vt==168000000u&&fl==2037)||(vt==124800000u&&fl==1513);
 return 0;
}
/* The table above is read from the real installed sensor libraries. Do not
 * classify a mode by cropped picture dimensions: those can be identical
 * while the active pixel clock differs. */
static inline int talkman_program_exposure(const struct talkman_aec_timing *t,
 unsigned profile,uint64_t start,uint64_t now,unsigned lines,uint32_t *us){
 if(!t||!us||(t->version!=1&&t->version!=3)||t->reserved||t->profile!=profile||
    !lines||!t->monotonic_us||(t->version==1&&t->monotonic_us<start)||
    now<t->monotonic_us||
    (t->version==1&&(!t->frame||now-t->monotonic_us>250000u))||
    (t->version==3&&t->frame)||
    !talkman_timing_mode_valid(profile,t->line_length,t->vt_clock,t->frame_length))return 1;
 /* The rear long-exposure wrapper can round its requested coarse lines when
  * applying a hardware integration shift. V1 carries requested lines only;
  * do not mislabel those as exact programmed integration above65515. */
 if((profile==0&&lines>65515u)||(profile==1&&lines>65526u))return 1;
 uint64_t step=(uint64_t)t->line_length*1000000u;
 if(lines>(UINT64_MAX-t->vt_clock/2)/step)return 2;
 uint64_t n=(uint64_t)lines*step;
 uint64_t value=(n+t->vt_clock/2)/t->vt_clock;
 if(!value||value>32000000u)return 2;
 *us=(uint32_t)value;return 0;
}
/* AUTO additionally requires native AEC target-line correspondence. Manual
 * sensor requests bypass that target, so their separate consumer uses the
 * actual current-session sensor PROGRAM with a live owned mode. Native
 * configuration can precede the AWB port start; its lifetime is the native
 * context, not the later AWB event's timestamp. Never refresh that timestamp.
 * Neither path claims an I2C acknowledgement or sensor-applied-frame tag. */
static inline int talkman_timing_exposure(const struct talkman_aec_timing *t,
 unsigned profile,uint64_t start,uint64_t now,unsigned lines,uint32_t *us){
 if(!t||t->version!=1||t->lines!=lines)return 1;
 return talkman_program_exposure(t,profile,start,now,lines,us);
}
/* Manual AE: the optional V2 snapshot verifies the actual register list's
 * coarse integration, rear shift and both sensors' frame length. Keep the
 * existing V1/AUTO/AF guards.
 * A sensor PROGRAM remains distinct from I2C ACK/applied-frame feedback. */
static inline int talkman_register_program_exposure(const struct talkman_aec_timing *t,
 unsigned profile,uint64_t start,uint64_t now,const struct talkman_exposure_program *p,uint32_t *us){
 if(!t||!p||!us||t->version!=3||p->version!=2||p->gain.version!=1||p->gain.reserved||
    profile>1||!p->gain.lines||p->gain.lines>(profile?65526u:398407u)||!p->gain.monotonic_us||p->gain.monotonic_us<start||p->gain.monotonic_us>now||
    !p->coarse_lines||p->coarse_lines>(profile?65526u:65515u)||p->integration_shift>(profile?0u:7u)||
    p->frame_length>65535u||p->frame_length<p->coarse_lines+(profile?9u:20u))return 1;
 uint32_t check;if(talkman_program_exposure(t,profile,start,now,1,&check))return 1;
 unsigned factor=1u<<p->integration_shift;
 if(p->coarse_lines!=(p->gain.lines+factor-1u)/factor)return 1;
 uint64_t effective=(uint64_t)p->coarse_lines*factor;
 uint64_t value=(effective*t->line_length*1000000u+t->vt_clock/2u)/t->vt_clock;
 if(!value||value>32000000u)return 2;
 *us=(uint32_t)value;return 0;
}
static inline int talkman_register_program_period(const struct talkman_aec_timing *t,
 unsigned profile,uint64_t start,uint64_t now,const struct talkman_exposure_program *p,uint32_t *us){
 uint32_t integration;if(!us||talkman_register_program_exposure(t,profile,start,now,p,&integration))return 1;
 uint64_t lines=(uint64_t)p->frame_length<<p->integration_shift;
 uint64_t value=(lines*t->line_length*1000000u+t->vt_clock-1u)/t->vt_clock;
 if(value<integration||value>32000000u)return 2;
 *us=(uint32_t)value;return 0;
}
static inline int talkman_register_program_matches(const struct talkman_exposure_program *a,
 const struct talkman_exposure_program *b,uint64_t start,uint64_t now){
 return a&&b&&a->version==2&&b->version==2&&b->gain.version==1&&!b->gain.reserved&&
  b->gain.monotonic_us&&b->gain.monotonic_us>=start&&b->gain.monotonic_us<=now&&
  a->coarse_lines==b->coarse_lines&&a->integration_shift==b->integration_shift&&a->frame_length==b->frame_length&&
  a->gain.lines==b->gain.lines&&a->gain.requested_q8==b->gain.requested_q8&&
  a->gain.analog_q8==b->gain.analog_q8&&a->gain.digital_q8==b->gain.digital_q8;
}
#endif
