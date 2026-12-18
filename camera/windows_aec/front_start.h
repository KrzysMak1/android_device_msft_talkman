#ifndef TALKMAN_FRONT_START_H
#define TALKMAN_FRONT_START_H
#include <stdint.h>

#define TALKMAN_FRONT_START_PROPERTY "persist.vendor.camera.talkman.re16.frontstart"
#define TALKMAN_FRONT_START_WB_WINDOW_US 750000u
#define TALKMAN_FRONT_START_AE_WINDOW_US 2000000u

static inline uint32_t talkman_front_start_lines(uint32_t ll,uint32_t vt,uint32_t fll,uint32_t margin){
 if(!ll||!vt||fll<=margin)return 0;
 /* qccamcore 0x43f794 initializes CResults at 15 ms, unity gain. */
 uint64_t divisor=(uint64_t)ll*1000000u;
 uint64_t lines=(15000ull*vt+divisor/2)/divisor;
 if(lines>fll-margin)lines=fll-margin;
 return (uint32_t)lines;
}

/* Round 4: scene-independent AE hand-over.
 *
 * The Windows solver is fed statistics whose exposure label (the register
 * program) runs ahead of the exposure that actually produced them (about
 * three SOFs on this ISP). Right after the first SOF the stats are also at the
 * noise floor (BHIST mean 1) whatever the scene is, so the very first reply is
 * always the maximum, 4032 lines x 16. The native AE ramps in ~0.3 s to a
 * sensible exposure in every scene recorded so far (dim room, daylight).
 *
 * Therefore the native exposure keeps control until
 *   - the exposure has been constant (+-TOL) for long enough that a statistics
 *     frame is guaranteed to show it (stats frame >= run start + LAG),
 *   - and the Windows request agrees with it within AGREE (no leftover memory
 *     of the dark first statistics), or WAIT_US elapsed.
 * After the hand-over the applied product follows Windows with a per-SOF slew
 * limit for SLEW_US. Nothing here depends on a fixed exposure ceiling. */
#define TALKMAN_FRONT_START_SETTLE_TOL 0.08
#define TALKMAN_FRONT_START_SETTLE_LAG 4u
#define TALKMAN_FRONT_START_AGREE 1.5
#define TALKMAN_FRONT_START_WAIT_US 900000u
#define TALKMAN_FRONT_START_SLEW 1.10
#define TALKMAN_FRONT_START_SLEW_US 1200000u

enum talkman_front_start_wait {
 TALKMAN_FRONT_START_OPEN=0,        /* Windows result may be applied */
 TALKMAN_FRONT_START_SETTLING=1,    /* native exposure still moving */
 TALKMAN_FRONT_START_DISAGREE=2     /* Windows request far from the settled native one */
};
enum talkman_front_start_takeover {
 TALKMAN_FRONT_START_BY_SETTLED=1,
 TALKMAN_FRONT_START_BY_TIMEOUT=2
};

/* All products are microseconds x total gain. */
struct talkman_front_start_ae {
 uint64_t first_us,taken_us;
 uint32_t run_frame,last_frame;
 double run_ref,last_product;
 int taken;
};

static inline double talkman_front_start_product(uint32_t lines,uint32_t ll,uint32_t vt,float gain){
 if(!vt||!(gain>0.f))return 0;
 return (double)lines*ll*1000000.0*gain/vt;
}

static inline void talkman_front_start_begin(struct talkman_front_start_ae *st,uint64_t now){
 *st=(struct talkman_front_start_ae){.first_us=now};
}

/* Track the native request while the native AE owns the exposure. */
static inline void talkman_front_start_note_native(struct talkman_front_start_ae *st,
 uint32_t frame,double product){
 if(!(product>0))return;
 const double ratio=st->run_ref>0?product/st->run_ref:0;
 if(!st->run_frame||frame<st->last_frame||ratio<1.0-TALKMAN_FRONT_START_SETTLE_TOL||
    ratio>1.0+TALKMAN_FRONT_START_SETTLE_TOL){st->run_frame=frame;st->run_ref=product;}
 st->last_frame=frame;
}

/* Returns TALKMAN_FRONT_START_OPEN when the Windows result for statistics
 * frame stats_frame may replace the native one; *takeover is set on the SOF
 * where control changes hands. */
static inline int talkman_front_start_gate(struct talkman_front_start_ae *st,uint64_t now,
 uint32_t stats_frame,double windows_product,double native_product,int *takeover){
 *takeover=0;
 if(st->taken)return TALKMAN_FRONT_START_OPEN;
 if(!st->first_us||now<st->first_us||!(native_product>0)||!(windows_product>0))
  return TALKMAN_FRONT_START_SETTLING;
 if(now-st->first_us>=TALKMAN_FRONT_START_WAIT_US){
  st->taken=1;st->taken_us=now;*takeover=TALKMAN_FRONT_START_BY_TIMEOUT;
  return TALKMAN_FRONT_START_OPEN;
 }
 const int settled=st->run_frame&&stats_frame>=st->run_frame+TALKMAN_FRONT_START_SETTLE_LAG;
 const int agree=windows_product*TALKMAN_FRONT_START_AGREE>=native_product&&
                 windows_product<=native_product*TALKMAN_FRONT_START_AGREE;
 if(settled&&agree){
  st->taken=1;st->taken_us=now;*takeover=TALKMAN_FRONT_START_BY_SETTLED;
  return TALKMAN_FRONT_START_OPEN;
 }
 return settled?TALKMAN_FRONT_START_DISAGREE:TALKMAN_FRONT_START_SETTLING;
}

/* Limit the SOF-to-SOF change of the applied product just after hand-over. The
 * product may also not climb beyond AGREE x the native request (it can always
 * stay where it is), so the memory of the dark first statistics cannot push a
 * timed-out hand-over above the exposure the native AE considers right. */
static inline double talkman_front_start_slew(const struct talkman_front_start_ae *st,
 uint64_t now,double requested,double native_product){
 if(!st->taken||now<st->taken_us||now-st->taken_us>=TALKMAN_FRONT_START_SLEW_US||
    !(st->last_product>0)||!(requested>0))return requested;
 const double lo=st->last_product/TALKMAN_FRONT_START_SLEW;
 double hi=st->last_product*TALKMAN_FRONT_START_SLEW;
 if(native_product>0){
  double bound=native_product*TALKMAN_FRONT_START_AGREE;
  if(bound<st->last_product)bound=st->last_product;
  if(hi>bound)hi=bound;
 }
 return requested<lo?lo:requested>hi?hi:requested;
}

static inline void talkman_front_start_applied(struct talkman_front_start_ae *st,double product){
 if(product>0)st->last_product=product;
}

/* Lines that give the wanted product at an unchanged gain. */
static inline uint32_t talkman_front_start_lines_for(double product,uint32_t ll,uint32_t vt,
 uint32_t lines,float gain,uint32_t max_lines){
 if(!(product>0)||!ll||!vt||!lines||!(gain>=1.f&&gain<=256.f))return lines;
 double want=product*vt/(1000000.0*ll*gain)+0.5;
 if(max_lines&&want>max_lines)want=max_lines;
 return want<1.0?1u:(uint32_t)want;
}
#endif
