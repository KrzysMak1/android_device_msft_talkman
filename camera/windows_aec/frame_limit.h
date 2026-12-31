#ifndef TALKMAN_AEC_FRAME_LIMIT_H
#define TALKMAN_AEC_FRAME_LIMIT_H
#include <stdint.h>
#include <string.h>

#define TALKMAN_AEC_FRAME_PROP "persist.vendor.camera.talkman.re16.winaelimit"
#define TALKMAN_AEC_VIDEO_ON 3u
#define TALKMAN_AEC_VIDEO_PROP "persist.vendor.camera.talkman.re16.winvideoae"
/* NOT 1:1 with Windows. Clark STREAMON carries mct_stream_info_t.
 * Distinguish the encoder stream (CAM_STREAM_TYPE_VIDEO) from preview
 * even when both use the same sensor mode and fixed FPS. */
static inline unsigned talkman_aec_stream_action(uint32_t identity,const void *info){
 uint32_t fields[2];
 if(!info)return 1;
 memcpy(fields,info,sizeof(fields));
 return fields[0]==identity&&fields[1]==4?TALKMAN_AEC_VIDEO_ON:1;
}

/* LumiaDeviceMFT 0x100198d2..0x10019a32. Use the requested Q8 range,
 * before clamping to physical FPS. NOT 1:1 with Windows: unequal bounds
 * stand in for its VFR bit. Without a range keep the sensor guard. */
static inline uint32_t talkman_aec_frame_limit(int video,uint32_t lo,uint32_t hi){
 if(!video||lo!=hi)return 66000u;
 if(lo<256||hi>120u*256u)return UINT32_MAX;
 return 256000000u/hi-300u;
}
#endif
