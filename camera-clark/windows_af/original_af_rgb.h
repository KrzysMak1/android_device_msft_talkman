#ifndef TALKMAN_ORIGINAL_AF_RGB_H
#define TALKMAN_ORIGINAL_AF_RGB_H
#include "af_rgb_protocol.h"
static inline uintptr_t original_af_rgb_planes(uintptr_t statistics,int caf_rgb){
 /* 493368 (CopyAndConvertSumNumGrid) writes the normalized 8-bit R/G/B planes
  * at statistics+0x110/0x114/0x118. GetAFInputData (4943e8) hands the
  * statistics+0x12c/0x130/0x134 planes to the AF input, and nothing in this
  * port fills those (verified by emulation and by every real capture: all
  * zero, FNV 02b7edc5). Default (caf_rgb=0) keeps the historical +0x12c view;
  * CAF with persist.camera.talkman.cafrgb=1 uses the filled +0x110 planes. */
 return statistics+(caf_rgb?0x110:0x12c);
}
static int original_af_rgb_bind(struct original_af_engine *e,const struct af_rgb_payload *p,
 struct af_rgb_reply *r,int caf_rgb){
 const struct talkman_awb_grid *g=&p->grid;
 uint32_t descriptor[0xc0/4]={0};descriptor[8/4]=1;descriptor[0x38/4]=1;descriptor[0x3c/4]=8;
 descriptor[0x68/4]=1;descriptor[0x6c/4]=2;
 uint16_t *dimensions=(void *)((uint8_t *)descriptor+0x70);
 dimensions[0]=g->h;dimensions[1]=g->v;dimensions[2]=g->region_w;dimensions[3]=g->region_h;
 const unsigned slots[4]={0x40,0x50,0x48,0x4c};
 for(unsigned c=0;c<4;c++){descriptor[slots[c]/4]=(uintptr_t)g->sum[c];descriptor[(slots[c]+20)/4]=(uintptr_t)g->count[c];}
 FN(f3,0x493368)(e->statistics,(uintptr_t)descriptor,0);
 r->h=*(uint16_t *)(e->statistics+0x15e);r->v=*(uint16_t *)(e->statistics+0x160);
 if(r->h!=g->h||r->v!=g->v)return 1;
 uint32_t hash=2166136261u;
 const uintptr_t planes=original_af_rgb_planes(e->statistics,caf_rgb);
 for(unsigned c=0;c<3;c++){
  const uint8_t *plane=*(const uint8_t **)(planes+4*c);if(!plane)return 2;
  for(unsigned i=0;i<r->h*r->v;i++)hash=(hash^plane[i])*16777619u;
 }
 r->version=TALKMAN_AF_RGB_VERSION;r->source_frame=p->frame;r->identity=p->identity;r->normalized_fnv=hash;
 return 0;
}
#endif
