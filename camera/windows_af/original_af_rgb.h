#ifndef TALKMAN_ORIGINAL_AF_RGB_H
#define TALKMAN_ORIGINAL_AF_RGB_H
#include "af_rgb_protocol.h"
static int original_af_rgb_bind(struct original_af_engine *e,const struct af_rgb_payload *p,
 struct af_rgb_reply *r){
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
 for(unsigned c=0;c<3;c++){
  const uint8_t *plane=*(const uint8_t **)(e->statistics+0x12c+4*c);if(!plane)return 2;
  for(unsigned i=0;i<r->h*r->v;i++)hash=(hash^plane[i])*16777619u;
 }
 r->version=TALKMAN_AF_RGB_VERSION;r->source_frame=p->frame;r->identity=p->identity;r->normalized_fnv=hash;
 return 0;
}
#endif
