#ifndef TALKMAN_LSC_PROTOCOL_H
#define TALKMAN_LSC_PROTOCOL_H
#include <stdint.h>
#ifndef LSC_SOCKET
#define LSC_SOCKET "/data/vendor/camera/talkman-stock-lsc.sock"
#endif
#ifndef LSC_FRONT_SOCKET
#define LSC_FRONT_SOCKET "/data/vendor/camera/talkman-stock-front-lsc.sock"
#endif
#define LSC_MAGIC 0x3143534cU
#define LSC_META_MAGIC 0x324d534cU
#define LINEAR_MAGIC 0x314e494cU
#define COLOR_VIEW_MAGIC 0x31564343U
#define COLOR_STILL_MAGIC 0x31534343U
#define COLOR_ORIGINAL_VIEW_MAGIC 0x32564343U
#define COLOR_ORIGINAL_STILL_MAGIC 0x32534343U
/* The extended reply carries color math only. Hardware WB and CCM gain
 * come from separate Windows settings and are intentionally absent. */
#define COLOR_SRGB_VIEW_MAGIC 0x33564343U
#define COLOR_SRGB_STILL_MAGIC 0x33534343U
#define LSC_ORIGINAL_CCT_MAGIC 0x314f534cU
#define LSC_ORIGINAL_CCT_META_MAGIC 0x324f534cU
/* Same 20-byte lsc_request layout; blue_q8 carries IEEE-754 float scene lux. */
#define LSC_ORIGINAL_CCT_LUX_MAGIC 0x334f534cU
#define LSC_ORIGINAL_CCT_LUX_META_MAGIC 0x344f534cU
#define LSC_TEMPORAL_MAGIC 0x355f534cU
#define LSC_TEMPORAL_META_MAGIC 0x365f534cU
struct color_original_request {uint32_t magic,sequence,analog_q8,digital_q8;uint8_t original_awb[112];};
_Static_assert(sizeof(struct color_original_request)==128,"original AWB color input");
struct color_request {uint32_t magic,sequence,response_q8,analog_q8,digital_q8;};
struct color_reply {uint32_t magic,sequence,status;int32_t matrix[9];uint32_t desaturation;};
struct color_srgb_reply {
 struct color_reply plain;
 int32_t full[9];
};
_Static_assert(sizeof(struct color_reply)==52,"original color reply ABI");
_Static_assert(sizeof(struct color_srgb_reply)==88,"extended color reply ABI");
struct linear_request {uint32_t magic,sequence,analog_q8,digital_q8,reserved;};
struct linear_curve {uint16_t knees[8],base[9],padding;float delta[9];};
struct linear_reply {uint32_t magic,sequence,status;uint16_t black[4];struct linear_curve curves[4];};
struct lsc_request {uint32_t magic,sequence,red_q8,blue_q8,gain_q8;};
struct lsc_temporal_request {
 struct lsc_request base; /* base carries original CCT, scene lux and paired gain */
 uint32_t awb_result_mode;
 uint64_t stream;
};
_Static_assert(sizeof(struct lsc_temporal_request)==32,"LSC temporal request");
struct lsc_reply {
 uint32_t magic,sequence,status,cct;
 float strength;
 /* Actual native ISP table layout: R,Gr,B,Gb; 17x13 points per plane. */
 float gains[4*221];
};
#endif
