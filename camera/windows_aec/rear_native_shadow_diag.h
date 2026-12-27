/* Source-only diagnostic experiment for native rear AE handoff. No sensor
 * state mutation. All observations refer to callback values, not an ACK. */
#ifndef TALKMAN_REAR_NATIVE_SHADOW_DIAG_H
#define TALKMAN_REAR_NATIVE_SHADOW_DIAG_H
#include <stdint.h>
#define TALKMAN_REAR_SHADOW_PROP "persist.vendor.camera.talkman.re16.rearshadowdiag"
#define TALKMAN_REAR_SHADOW_LIMIT 32u
struct talkman_rear_shadow_diag {
 uint32_t reports, last_sequence;
 uint64_t last_epoch;
 uint32_t last_generation;
 unsigned enabled;
};
struct talkman_rear_shadow_observation {
 uint64_t now_us, received_us, epoch, reply_epoch;
 uint32_t generation, reply_generation, sequence, source_frame, native_frame;
 uint32_t native_lines, line_length, vt_clock, shadow_us;
 unsigned profile, selected, active, manual, locked, ev, fallback, led_mode;
 unsigned busy, latest_result, source_led_clear;
};
struct talkman_rear_shadow_measurement {
 uint32_t native_us, shadow_us, native50_us, native60_us, shadow50_us, shadow60_us;
 uint64_t age_us;
};
#define TALKMAN_SHADOW_GRID_BELOW UINT32_MAX
static inline int talkman_rear_shadow_enabled(int len,char value){return len==1&&value=='1';}
/* The nearest integral bright/dark cycle of a 50/60 Hz mains source (100/120
 * changes per second) expressed as an approximate microsecond residual. A
 * shutter below one cycle is deliberately not labelled grid-aligned. */
static inline uint32_t talkman_shadow_grid_distance(uint32_t us,uint32_t cycles){
 if(us<1000000u/cycles)return TALKMAN_SHADOW_GRID_BELOW;
 const uint32_t remainder=(uint32_t)((uint64_t)us*cycles%1000000u);
 const uint32_t distance=remainder<500000u?remainder:1000000u-remainder;
 return (distance+cycles/2u)/cycles;
}
static inline int talkman_rear_shadow_note(struct talkman_rear_shadow_diag *d,
 const struct talkman_rear_shadow_observation *o,struct talkman_rear_shadow_measurement *m){
 if(!d->enabled||d->reports>=TALKMAN_REAR_SHADOW_LIMIT||o->profile||
    o->selected!=2||!o->active||o->manual||o->locked||o->ev||o->fallback!=6||
    (o->led_mode!=1&&o->led_mode!=2)||o->busy||!o->latest_result||!o->source_led_clear||
    !o->epoch||o->epoch!=o->reply_epoch||o->generation!=o->reply_generation||
    !o->sequence||!o->source_frame||!o->native_frame||
    (uint32_t)(o->native_frame-o->source_frame)>4u||
    !o->received_us||o->now_us<o->received_us||o->now_us-o->received_us>120000u||
    !o->line_length||o->line_length>100000u||!o->vt_clock||!o->native_lines||
    o->native_lines>398407u||!o->shadow_us||o->shadow_us>1000000u||
    (d->last_epoch==o->epoch&&d->last_generation==o->generation&&d->last_sequence==o->sequence))return 0;
 const uint64_t native=(uint64_t)o->native_lines*o->line_length*1000000u;
 const uint64_t rounded=(native+o->vt_clock/2u)/o->vt_clock;
 if(!rounded||rounded>1000000u)return 0;
 *m=(struct talkman_rear_shadow_measurement){
  .native_us=(uint32_t)rounded,.shadow_us=o->shadow_us,
  .native50_us=talkman_shadow_grid_distance((uint32_t)rounded,100u),
  .native60_us=talkman_shadow_grid_distance((uint32_t)rounded,120u),
  .shadow50_us=talkman_shadow_grid_distance(o->shadow_us,100u),
  .shadow60_us=talkman_shadow_grid_distance(o->shadow_us,120u),
  .age_us=o->now_us-o->received_us};
 d->last_epoch=o->epoch;d->last_generation=o->generation;d->last_sequence=o->sequence;
 ++d->reports;return 1;
}
#endif
