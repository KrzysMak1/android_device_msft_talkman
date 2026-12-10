#ifndef TALKMAN_AEC_LIVE_H
#define TALKMAN_AEC_LIVE_H
#include <stdint.h>
#include "aec_protocol.h"
int talkman_windows_aec_mode_v1(void);
/* Read-only ordinary AUTO/EV0 context; generation invalidates pending gamma. */
int talkman_windows_aec_gamma_state_v1(unsigned profile,uint64_t start,uint32_t *generation);
void talkman_windows_aec_stream_v1(unsigned profile,uint64_t start,uint32_t session,unsigned action);
void talkman_windows_aec_manual_v1(unsigned profile,uint64_t start,int manual);
void talkman_windows_aec_submit_v1(unsigned profile,uint64_t start,uint32_t frame,int wb_mode,
 const struct talkman_exposure_program *program,const void *bg,const void *hist);
void talkman_windows_aec_native(void *ctx,unsigned type,const void *parameter,void *out,int status);
void talkman_windows_aec_close(void *ctx);
#endif
