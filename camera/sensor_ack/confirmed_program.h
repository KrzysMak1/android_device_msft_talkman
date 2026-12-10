#ifndef TALKMAN_CONFIRMED_PROGRAM_H
#define TALKMAN_CONFIRMED_PROGRAM_H
#include <string.h>
#include "sensor_ack.h"
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
/* Exact value/order/session binding. This establishes only the completed
 * driver write, never which physical image integrated with those settings. */
static inline int talkman_program_confirmed(unsigned profile,uint64_t start,uint64_t now,
 const struct talkman_exposure_program_v3 *p,const struct talkman_sensor_ack_registers *r){
 if(!p||!r||profile>1||!start||now<start||p->version!=3||r->version!=2||r->reserved)return 1;
 const struct talkman_exposure_program *v=&p->program;
 const struct talkman_gain_snapshot *g=&v->gain;const struct talkman_sensor_ack *a=&r->ack;
 unsigned count=profile?p->register_count:17,offset=profile?1:2;
 if((profile&&count!=8&&count!=16)||p->register_count!=count||a->register_count!=count||v->version!=2||g->version!=1||g->reserved||
    !g->lines||g->analog_q8<256||g->digital_q8<256||a->version!=1||a->profile!=profile||
    !a->generation||!a->sequence||a->reserved[0]||a->reserved[1]||
    g->monotonic_us<start||a->monotonic_us<g->monotonic_us||a->monotonic_us>now)return 2;
 if(memcmp(p->registers,r->registers,sizeof(p->registers)))return 3;
 /* Front: the gain snapshot must equal the decoded analog code and sensor digital gain. */
 if(profile&&(a->analog_code>=256||g->analog_q8!=65536u/(256u-a->analog_code)||g->digital_q8!=a->digital_code[0]))return 4;
 const struct talkman_register_write *t=p->registers;
 if(v->coarse_lines!=a->coarse_lines||v->integration_shift!=a->integration_shift||v->frame_length!=a->frame_length||
    v->coarse_lines!=((uint32_t)t[offset+2].value*256+t[offset+3].value)||
    v->frame_length!=((uint32_t)t[offset].value*256+t[offset+1].value)||
    v->integration_shift!=(profile?0:t[1].value)||v->integration_shift>7||
    v->coarse_lines!=((uint64_t)g->lines+(1u<<v->integration_shift)-1)/(1u<<v->integration_shift))return 4;
 return 0;
}
#endif
