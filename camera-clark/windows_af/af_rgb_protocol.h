#ifndef TALKMAN_AF_RGB_PROTOCOL_H
#define TALKMAN_AF_RGB_PROTOCOL_H
#include "af_protocol.h"
#include "../windows_awb/awb_protocol.h"
#define TALKMAN_AF_RGB_VERSION 5u
#define AF_RGB_MAX_AGE_US 200000u
/* Legacy v4 stays exactly20592/112 bytes. v5 adds actual completed BG,
 * carrying the same native ISP frame and an authenticated producer session.
 * No resampling, preview pixels, fabricated scene, or applied-exposure claim. */
struct af_rgb_payload {
 uint32_t frame,identity;uint64_t received_us;
 struct talkman_awb_grid grid;uint32_t reserved;
};
struct af_rgb_request {struct af_request base;struct af_rgb_payload rgb;};
struct af_rgb_reply {
 struct af_reply base;
 uint32_t version,source_frame,identity,normalized_fnv,h,v;
};
_Static_assert(sizeof(struct af_rgb_payload)==124472,"AF RGB payload v5");
_Static_assert(sizeof(struct af_rgb_request)==145064,"AF RGB request v5");
_Static_assert(sizeof(struct af_rgb_reply)==136,"AF RGB reply v5");
static inline int af_rgb_grid_valid(const struct talkman_awb_grid *g){
 if(!g||g->h!=64||g->v!=48||g->region_w<2||g->region_w>256||g->region_h<2||g->region_h>256||
    ((g->region_w|g->region_h)&1)||g->pixels!=g->region_w*g->region_h)return 0;
 for(unsigned c=0;c<4;c++){
  if(!g->maximum[c]||g->maximum[c]>255)return 0;
  for(unsigned i=0;i<3072;i++)if(g->count[c][i]>g->pixels/4||g->sum[c][i]>g->count[c][i]*255u)return 0;
 }
 return 1;
}
static inline int af_rgb_validate(const struct af_rgb_payload *p,uint32_t frame,uint64_t now){
 return !p||!frame||p->frame!=frame||!(p->identity&0xffff0000u)||p->reserved||!p->received_us||
  now<p->received_us||now-p->received_us>AF_RGB_MAX_AGE_US||!af_rgb_grid_valid(&p->grid);
}
#endif
