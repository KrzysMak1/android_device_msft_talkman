#ifndef TALKMAN_AWB_PROTOCOL_H
#define TALKMAN_AWB_PROTOCOL_H
#include <stdint.h>
#define TALKMAN_AWB_MAGIC 0x31425757u
#define TALKMAN_AWB_VERSION 2u
#define TALKMAN_AWB_FACE_VERSION 4u /* kelvin and reserved carry four uint16 BG edges */
#define TALKMAN_KELVIN_MAGIC 0x314b4257u
struct talkman_kelvin_request {uint32_t magic,version,sequence,kelvin;};
struct talkman_kelvin_reply {uint32_t magic,sequence,status,kelvin;uint32_t gains_q8[3];};
_Static_assert(sizeof(struct talkman_kelvin_request)==16,"Kelvin request v1");
_Static_assert(sizeof(struct talkman_kelvin_reply)==28,"Kelvin reply v1");
#define TALKMAN_BG_REGIONS 3888u
/* Verified actual ISP44 parser189a0:36-byte header, then8 normal arrays.
 * Saturated arrays/trailing flag in the native248872-byte buffer are not
 * represented. ISP44 leaves its saturated-statistics flag zero. The original
 * Windows normalizer derives its own clipped-pixel fraction from real counts.
 */
struct talkman_awb_grid {
 uint32_t h,v,offset_x,offset_y,pixels,region_h,region_w;
 uint16_t maximum[4];
 uint32_t sum[4][TALKMAN_BG_REGIONS],count[4][TALKMAN_BG_REGIONS];
};
struct talkman_awb_request {
 uint32_t magic,version,sequence,frame,exposure_us,analog_q8,digital_q8;
 uint32_t preview_control,gain_cap_q8,windows_mode,kelvin,reserved;
 struct talkman_awb_grid grid;uint32_t histogram[4][256];
};
struct talkman_awb_reply {
 uint32_t magic,sequence,frame,status;
 uint8_t original_output[112];
 uint32_t grid_fnv;
};
_Static_assert(sizeof(struct talkman_awb_grid)==124452,"ISP44 BG normal prefix");
_Static_assert(sizeof(struct talkman_awb_request)==128596,"AWB request v2");
_Static_assert(sizeof(struct talkman_awb_reply)==132,"AWB reply v2");
#endif
