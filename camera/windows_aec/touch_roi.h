#ifndef TALKMAN_AEC_TOUCH_ROI_H
#define TALKMAN_AEC_TOUCH_ROI_H
/* Touch metering region for the original AEC (persist.vendor.camera.talkman.re16.touchae).
 *
 * Windows: the app's region of interest reaches the AE list as one TROI of type 0
 * through 0x48deb4(settings,1,roi,is_face=0) (driver nokia_plugin_config_roi
 * 0x53b52c, MFT OnSetRoiIspControl 0x1001c488). That call takes the touch latch
 * settings+0x1e0, so a later face (is_face=1) yields; without a region 0x48db90
 * drops the latch and the list. AWB is untouched: the MFT advertises only focus
 * and exposure regions.
 *
 * Android: HAL3 AE_REGIONS arrives in aec_set_parameters as type 58 (the native
 * core ignores it): u8 enable +8, s32 left/top/width/height +0xc..+0x18 in sensor
 * output pixels, s32 weight +0x60. */
#include <stdint.h>
#include <string.h>

#include "front_face.h"

#define TALKMAN_NATIVE_AEC_ROI_RECT 58u
#define TALKMAN_AEC_TOUCH_VERSION 3u
#define TALKMAN_TOUCH_LIMIT 16384
#define TALKMAN_TOUCH_PROP "persist.vendor.camera.talkman.re16.touchae"
#define TALKMAN_TOUCH_FACE3A_PROP "persist.debug.lumia.face3a"

/* Version 3: the unchanged request followed by the BG pixel edges of the touch
 * region. reserved[] keeps the face edges of version 2, or zero without a face.
 * Without a touch region the bridge sends version 1/2 exactly as before. */
struct talkman_aec_touch_request {
 struct talkman_aec_request base;
 uint16_t edges[4];
};
_Static_assert(sizeof(struct talkman_aec_touch_request)==128768,"AEC request v3");
_Static_assert(__builtin_offsetof(struct talkman_aec_touch_request,edges)==128760,"AEC request v3 extension");

/* Both actual property reads must return exactly the documented value. The
 * application caches face3a when the camera controller is created; this gate
 * cannot establish that identity. Set face3a=0 before a fresh controller. */
static inline int talkman_touch_gate(int touch_len,char touch,int face_len,char face)
{
 return touch_len==1&&touch=='1'&&face_len==1&&face=='0';
}

struct talkman_touch_roi {
 uint32_t left, top, width, height; /* sensor pixels; width 0 = none */
};

static inline void talkman_touch_parse(const void *parameter, struct talkman_touch_roi *roi)
{
 const uint8_t *p=parameter;
 int32_t v[4], weight;
 memset(roi,0,sizeof(*roi));
 if(!parameter)return;
 memcpy(v,p+0xc,sizeof(v));
 memcpy(&weight,p+0x60,sizeof(weight));
 /* Weight 0 disables the region (Android); Windows ignores weight 0 as well. */
 if(!p[8]||weight<=0||v[0]<0||v[1]<0||v[2]<=0||v[3]<=0||v[0]>TALKMAN_TOUCH_LIMIT||
    v[1]>TALKMAN_TOUCH_LIMIT||v[2]>TALKMAN_TOUCH_LIMIT||v[3]>TALKMAN_TOUCH_LIMIT)
  return;
 *roi=(struct talkman_touch_roi){(uint32_t)v[0],(uint32_t)v[1],(uint32_t)v[2],(uint32_t)v[3]};
}

/* Sensor rectangle to BG grid pixel edges, clipped to the grid. 0 = no region. */
static inline int talkman_touch_edges(const struct talkman_touch_roi *roi,
 const struct talkman_awb_grid *grid, uint16_t edges[4])
{
 uint32_t width, height;
 memset(edges,0,sizeof(uint16_t[4]));
 if(!roi->width||!roi->height||!talkman_face_grid_size(grid,&width,&height))
  return 0;
 uint32_t left=roi->left>grid->offset_x?roi->left-grid->offset_x:0;
 uint32_t top=roi->top>grid->offset_y?roi->top-grid->offset_y:0;
 uint32_t right=roi->left+roi->width, bottom=roi->top+roi->height;
 if(right<=grid->offset_x||bottom<=grid->offset_y)
  return 0;
 right-=grid->offset_x;
 bottom-=grid->offset_y;
 if(right>width)
  right=width;
 if(bottom>height)
  bottom=height;
 if(right<=left||bottom<=top)
  return 0;
 edges[0]=left;
 edges[1]=top;
 edges[2]=right;
 edges[3]=bottom;
 return 1;
}

/* TROI as the Windows paths build it: normalised floats, type 0, weight 0. */
static inline int talkman_touch_troi(const struct talkman_awb_grid *grid,
 const uint16_t edges[4], struct talkman_windows_face_roi *roi)
{
 memset(roi,0,sizeof(*roi));
 if(!talkman_windows_face_from_edges(grid,edges,roi))
  return 0;
 roi->type=0;
 return 1;
}

static inline int talkman_touch_present(const uint16_t edges[4])
{
 return (edges[0]|edges[1]|edges[2]|edges[3])!=0;
}
#endif
