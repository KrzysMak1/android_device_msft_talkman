#ifndef TALKMAN_AEC_LIVE_H
#define TALKMAN_AEC_LIVE_H
#include <stdint.h>
#include "aec_protocol.h"
int talkman_windows_aec_mode_v1(void);
/* Read-only ordinary AUTO/EV0 context; generation invalidates pending gamma. */
int talkman_windows_aec_gamma_state_v1(unsigned profile,uint64_t start,uint32_t *generation);
void talkman_windows_aec_stream_v1(unsigned profile,uint64_t start,uint32_t session,unsigned action);
void talkman_windows_aec_manual_v1(unsigned profile,uint64_t start,int manual);
void talkman_windows_aec_submit_v2(unsigned profile,uint64_t start,uint32_t frame,int wb_mode,int awb_locked,
 const struct talkman_exposure_program *program,const void *bg,const void *hist);
void talkman_windows_aec_native(void *ctx,unsigned type,const void *parameter,void *out,int status);
void talkman_windows_aec_close(void *ctx);
struct windows_tone_sample;
int talkman_windows_aec_tone_sample_v1(unsigned profile,uint32_t session,uint32_t aec_frame,struct windows_tone_sample *out);
struct talkman_re16_la40_lut;
/* E5 LUKA 19: ContrastLUTY of the original MICOPT step, published by the AEC worker (persist.vendor.camera.talkman.re16.la40=1). */
int talkman_windows_aec_contrast_lut_v1(struct talkman_re16_la40_lut *out);
/* F7: exact native SOF selected by the currently active AEC session. */
int talkman_windows_aec_contrast_lut_v2(uint32_t sof,uint64_t pix_us,struct talkman_re16_la40_lut *out);
#endif
