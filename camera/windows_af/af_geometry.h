#ifndef TALKMAN_AF_GEOMETRY_H
#define TALKMAN_AF_GEOMETRY_H
#include <stdint.h>
#include <math.h>
#include <string.h>
#include "af_protocol.h"
/* Original output uses normalized center/size. The native AF output carries
 * uint16 ROI coordinates; its port converts them to ISP44's int32 ROI.
 * Hardware divides each dimension by the number of regions and rounds DOWN
 * to even pixels. Preserve that quantization, never resample another grid.
 */
struct af_geometry {uint32_t generation;uint16_t left,top,width,height;uint32_t h,v,pixels;};
/* Core 0x51bb8c: clamp the even origin independently of cell division.
 * The minimum applies to the unsigned 16-bit size-minus-one field. */
struct af_bf_axis {uint32_t pos,cell;};
static inline struct af_bf_axis af_bf_axis_make(float start,uint32_t extent,
 uint32_t size,uint32_t count,uint32_t near,uint32_t minimum){
 uint32_t pos=(uint32_t)(start*size)&0xfffeu,far=(size-extent-2u)&0xfffeu;
 if(pos>far)pos=far;
 if(pos<near)pos=near;
 uint32_t field=(uint16_t)(((extent/count)&~1u)-1u);
 return (struct af_bf_axis){pos,field<minimum-1u?minimum:field+1u};
}
/* NOT 1:1 with Windows for unrepresentable grids. Clark's 9-bit fields
 * would wrap or its bounds check would drop the config. Send complete
 * even cells only, and use that same area for the merged BF echo. */
static inline uint32_t af_bf_fit(struct af_bf_axis a,uint32_t size,uint32_t count){
 uint32_t limit=((size-a.pos)/count)&~1u;
 if(limit>512)limit=512;
 if(a.cell==65536u)return 0;
 return a.cell>limit?limit:a.cell;
}
static inline int af_geometry_policy(struct af_geometry *g,const struct af_reply *r,
 uint32_t width,uint32_t height,uint32_t generation,int winbf){
 if(!g||!r||!generation||width<64||height<64||width>5344||height>3744||
 !r->h||r->h>18||!r->v||r->v>14||r->h*r->v>252)return -1;
 for(unsigned i=0;i<4;++i)if(!isfinite(r->window[i]))return -2;
 float left=r->window[0]-r->window[2]*.5f,top=r->window[1]-r->window[3]*.5f;
 if(r->window[2]<=0||r->window[3]<=0||left<0||top<0||left+r->window[2]>1.00001f||top+r->window[3]>1.00001f)return -3;
 uint32_t x=(uint32_t)(left*width)&~1u,y=(uint32_t)(top*height)&~1u;
 uint32_t w=(uint32_t)(r->window[2]*width),h=(uint32_t)(r->window[3]*height);
 if(winbf){
  if(left+r->window[2]>1.f||top+r->window[3]>1.f)return -3;
  struct af_bf_axis ax=af_bf_axis_make(left,w,width,r->h,20,4);
  struct af_bf_axis ay=af_bf_axis_make(top,h,height,r->v,2,2);
  uint32_t rw=af_bf_fit(ax,width,r->h),rh=af_bf_fit(ay,height,r->v);
  if(rw<4||rh<2)return -5;
  /* NOT 1:1 with Windows. ISP44 reads each plane count as uint16
   * (0x188c2..0x188de). A 512x512 cell needs an impossible 65536. */
  if(rw==512&&rh==512)rh=510;
  *g=(struct af_geometry){generation,ax.pos,ay.pos,rw*r->h,rh*r->v,r->h,r->v,rw*rh};
  return 0;
 }
 if(x<20){if(w<=20-x)return -4;w-=20-x;x=20;}
 if(y<2){if(h<=2-y)return -4;h-=2-y;y=2;}
 uint32_t rw=(w/r->h)&~1u,rh=(h/r->v)&~1u;
 if(rw<2||rh<2||x+w>width||y+h>height)return -5;
 *g=(struct af_geometry){generation,(uint16_t)x,(uint16_t)y,(uint16_t)w,(uint16_t)h,r->h,r->v,rw*rh};return 0;
}
static inline int af_geometry_make(struct af_geometry *g,const struct af_reply *r,
 uint32_t width,uint32_t height,uint32_t generation){
 return af_geometry_policy(g,r,width,height,generation,0);
}
static inline int af_geometry_accept(const struct af_geometry *g,const struct talkman_bf_frame *b){
 if(!g||!b||g->generation!=b->config_id||g->h!=b->h||g->v!=b->v)return 0;
 /* For the supported ISP44 layout each plane covers one Bayer
  * quarter. Original538f58 uses full region_width*region_height for NIPS.
  * Reject unsupported count layouts instead of inventing pixels_per_region.
  */
 if(g->pixels%4)return 0;
 for(unsigned c=0;c<4;++c)for(unsigned i=0;i<g->h*g->v;++i)
  if(b->count[c][i]!=g->pixels/4)return 0;
 return 1;
}
static inline void af_geometry_config(const struct af_geometry *g,uint8_t config[0xf8]){
 memcpy(config,&g->generation,4);
 /* Preserve the native parallel BF-scale channel. The AF port synchronizes
  * its requested channels before delivering a frame to af_process.
  */
 uint32_t mask;memcpy(&mask,config+4,4);mask|=1;memcpy(config+4,&mask,4);
 uint16_t roi[4]={g->left,g->top,g->width,g->height};memcpy(config+8,roi,8);
 memcpy(config+0xec,&g->h,4);memcpy(config+0xf0,&g->v,4);
}
#endif
