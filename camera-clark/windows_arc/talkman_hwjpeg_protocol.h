/* E8 (hardware JPEG for the ARC render): protocol v8 between the camera app and talkman-icarosd, and the
 * command line of the helper talkman-hwjpeg. Opt-in: persist.vendor.camera.talkman.re16.hwjpeg=1 (default 0).
 *
 * v8 request (abstract socket @talkman_arc, apps only), three memfds (SCM_RIGHTS):
 *   fd0: the ARC render, NV12 (Y plane then interleaved CbCr), src_w x src_h, tightly packed,
 *        starting at byte src_offset (the Artistic render of HDR sits in the second half),
 *   fd1: output memfd, receives the baseline JPEG of the window (no EXIF; the app adds it),
 *   fd2: the parameter block below.
 * struct talkman_arc_request: magic "TARC", version 8, camera 0, packet_bytes 0, sequence.
 * Reply (struct talkman_arc_reply): version 8, status 0 = ok, output_bytes = JPEG bytes in fd1,
 * width/height = JPEG size (dst_w x dst_h), elapsed_ms = helper wall time. Status 11..19 parameter checks,
 * 20 fork, 21/22 wait error/timeout (helper killed), 23 helper died on a signal, 100+N helper exit code N.
 * Any non-zero status: the app keeps its software encoder (Bitmap/YuvImage, quality 95). */
#ifndef TALKMAN_HWJPEG_PROTOCOL_H
#define TALKMAN_HWJPEG_PROTOCOL_H
#include <stdint.h>

#define TALKMAN_HWJPEG_PROP "persist.vendor.camera.talkman.re16.hwjpeg"
#ifndef TALKMAN_HWJPEG_EXE
#define TALKMAN_HWJPEG_EXE "/vendor/bin/talkman-hwjpeg"
#endif
#define TALKMAN_HWJPEG_VERSION 8u
#define TALKMAN_HWJPEG_MAGIC 0x504a5748u /* "HWJP" little endian */
#ifndef TALKMAN_HWJPEG_TIMEOUT_MS
#define TALKMAN_HWJPEG_TIMEOUT_MS 5000u /* helper: lock wait <= 2 s + encode; its own alarm is at 4 s */
#endif

/* Parameter block, version 2 (56 bytes): the window (crop) of the render is copied to the engine's input buffer;
 * if dst differs from the window the JPEG engine scales it (OMX output crop = dst, like the HAL's liveshot path
 * main_dim.dst_dim). Scaling is accepted only inside the range checked by hwj_check_params; otherwise the app
 * keeps its software scaler. */
struct talkman_hwjpeg_params {
  uint32_t magic;      /* TALKMAN_HWJPEG_MAGIC */
  uint32_t version;    /* 2 */
  uint32_t src_w, src_h;
  uint32_t src_offset; /* byte offset of the NV12 frame in fd0 */
  uint32_t left, top;  /* window inside the frame (even) */
  uint32_t win_w, win_h; /* window (even) */
  uint32_t quality;    /* 50..100, 95 like the software encoder */
  uint32_t flags;      /* 0 */
  uint32_t dst_w, dst_h; /* JPEG size (even); == window: no scaling */
  uint32_t reserved;
};
/* scaling range accepted by the checks (both axes the same direction, ratio 1/4 .. 4) */
#define TALKMAN_HWJPEG_SCALE_MAX 4u

/* Helper exit codes (reply status = 100 + code). */
enum {
  HWJ_OK = 0,
  HWJ_ARGS = 2,
  HWJ_PARAMS = 3,
  HWJ_ION = 4,
  HWJ_READ = 5,
  HWJ_OPEN = 6,
  HWJ_SESSION = 7,
  HWJ_START = 8,
  HWJ_TIMEOUT = 9,
  HWJ_JOBERR = 10,
  HWJ_BADJPEG = 11,
  HWJ_OUT = 12,
  HWJ_NOHW = 13 /* the engine library did not get /dev/jpeg0 (it would silently encode in software) */
};
#endif
