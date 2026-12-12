#ifndef TALKMAN_AF_PROTOCOL_H
#define TALKMAN_AF_PROTOCOL_H
#include "native_af_abi.h"
#include "original_ae_analysis.h"
#include "original_histogram_protocol.h"
#define TALKMAN_AF_MAGIC 0x31464157u
#define TALKMAN_AF_VERSION 4u
#define TALKMAN_AF_ACCEL_VALID 8u
#define TALKMAN_AF_POSTURE_LOST 15u
#define TALKMAN_AF_CAF_RGB 128u /* CAF: AF input uses the 493368 RGB planes (+0x110); persist.camera.talkman.cafrgb */
/* Explicit original-domain inputs. Unknown optional inputs use the original
 * constructor defaults, never fabricated measurements or native lux_idx as lux.
 * This wire format is private, versioned and has no kernel/hardware operations.
 */
struct af_request {
 uint32_t magic,version,command,sequence,frame,physical,busy,pixels;
 uint32_t mode,range,flags,controls,roi_type,reserved[3];
 float roi[4],viewport[4];
 float motion[2][3],zoom,pad;
 uint32_t ae[5];struct original_ae_analysis analysis;
 struct talkman_bf_frame bf;
 struct original_histogram_request histogram;
};
struct af_reply {
 uint32_t magic,sequence,status,frame;
 uint32_t original_result[8];
 float window[4];uint32_t h,v;
 float scale_window[4];uint32_t scale_h,scale_v;
 uint32_t input_accepted,reserved;
 uint32_t lux_valid,lux_level;
};
_Static_assert(offsetof(struct af_request,bf)==344,"AF wire offset");
_Static_assert(sizeof(struct af_request)==20592,"AF wire request");
_Static_assert(sizeof(struct af_reply)==112,"AF wire reply");
#endif
