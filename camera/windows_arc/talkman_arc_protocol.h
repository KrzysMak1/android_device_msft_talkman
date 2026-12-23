/* Private HAL <-> talkman-icarosd protocol: original Windows ARC (Icaros)
 * still processing. The request carries two memfds (SCM_RIGHTS):
 *   fd0: packet = 56-byte header + RAW16 plane (format verified by the
 *        original ARC harness: magic 0x5741524c, version 2, real PROGRAM
 *        analog/digital Q8 component gains; never Android ISO),
 *   fd1: output memfd, receives NV12 (width*height*3/2) on success.
 * Version 2 (multi-frame): camera|mode<<8|count<<16, count packets + output. For mode 3 (HDR), bit 24
 * asks for the Windows Artistic rendering too: the output then holds Natural NV12 followed by Artistic
 * NV12 (output_bytes = 2*width*height*3/2); if the Artistic run fails, only Natural is returned.
 * Version 2 mode 9 (LLF) is rear only with two packets. Incoming word [12] is zero and
 * word [13] carries the additional post-RAW gain Q8. The service replaces both with the
 * Clark sensor gains and passes the additional gain separately to the LLF worker.
 * Version 3 is the Nips3A bracketing mode/snapshot protocol. Status 3 on a mode write
 * means the mode was written and the worker has no readable snapshot yet.
 * Version 4 (R17, single still, Analyzer pipe): as version 1 plus a third memfd with
 * {float zoom; uint32 width, height, flags}: Windows zoom through the original ARC scaler
 * (Arc.Scaler / Arc.Scaler.Config[LowRes]); the output is width*height NV12 (reply width/height).
 * The rear packet may also be the 16:9 still window 5344x3008 (rows 368..3376), the input of Windows ARC.
 * Version 5 (R19, opt-in persist.camera.talkman.arc_dng=1): single still packet + output memfd; the service runs the
 * original Windows DNG encoder (talkman-icaros-dng) and writes the DNG file (variable size, reply output_bytes) into
 * the output; reply width/height = RAW size.
 * Version 6 (flash schedule query): camera and packet_bytes zero, no memfds. Reply version 6,
 * status zero, output_bytes is 1 iff persist.camera.talkman.winflash is enabled.
 * Reply width app flags: bit0 re16.stillfast, bit1 re16.videostart, bit2 re16.arclsc, bit3 re16.arcstill.
 * Version 7: version 1 for full rear RAW with a third fd containing 17x13 sites of
 * four interleaved little-endian float gains (R/G-even/G-odd/B), from the same
 * Camera2 capture result. Icaros receives this as an optional input grid.
 * Version 11 (B01, persist.vendor.camera.talkman.re16.arcface=1): face hint, sent on the same
 * connection just before a render request (v1/v2/v4/v7/v10): camera, packet_bytes zero and one
 * memfd of exactly 40 bytes (struct talkman_arc_face_hint, talkman_arc_face.h). Reply version 11,
 * status 0 = kept, otherwise ignored. It is used by that one render only, and only when camera and
 * raw_ns equal those of its reference (first) packet. A v6 reply height bit 8 reports the property.
 * Any failure keeps the native JPEG in the HAL. */
#ifndef TALKMAN_ARC_PROTOCOL_H
#define TALKMAN_ARC_PROTOCOL_H
#include <stdint.h>
#define TALKMAN_ARC_SOCKET "/data/vendor/camera/windows-arc.sock"
#define TALKMAN_ARC_MAGIC 0x43524154u /* "TARC" */
#define TALKMAN_ARC_VERSION 1u
#define TALKMAN_ARC_PACKET_MAGIC 0x5741524cu
#define TALKMAN_ARC_PACKET_HEADER 56u
struct talkman_arc_request {uint32_t magic,version,camera,packet_bytes,sequence;};
struct talkman_arc_reply {uint32_t magic,version,sequence,status,output_bytes,width,height,elapsed_ms;};
/* Packet header words (uint32 unless noted), as consumed by the harness:
 * [0]magic [1]version=2 [2]width [3]height [4]row stride bytes [5]bits
 * [6]Windows Bayer order 1..4 [7]exposure us [8]bits 0..15 Android ISO (the
 * service derives the Q8 gains from it), bits 16..23 exposure compensation in
 * 1/6 EV (signed) and bits 24..31 = 0xE5 when present (ARC "Settings.EvShift"); with the marker, bits 12..15 = 2..15
 * carry the Windows AwbMode + 1 (R10 ARC "Settings.AwbMode": 0 auto, 1 daylight, 2 cloudy, 3 incandescent,
 * 4 fluorescent) and the ISO is then bits 0..11 [9]plane bytes [10..11]timestamp ns (uint64)
 * [12]analog gain Q8 [13]sensor digital gain Q8. */
#define TALKMAN_ARC_W8_AWB(w) ((((w)>>24)==0xE5u&&(((w)>>12)&0xfu)>=2u)?(int)(((w)>>12)&0xfu)-1:-1)
#define TALKMAN_ARC_W8_ISO(w) (TALKMAN_ARC_W8_AWB(w)>=0?(w)&0x0fffu:(w)&0xffffu)
#endif
