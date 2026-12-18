#ifndef TALKMAN_APPLIED_WB_H
#define TALKMAN_APPLIED_WB_H
#include <stdint.h>
#include <dlfcn.h>
#include <string.h>
struct talkman_applied_wb {
 uint32_t version,session,frame,windows_mode;
 uint8_t original_output[112];
};
_Static_assert(sizeof(struct talkman_applied_wb)==128,"read-only applied WB snapshot");
/* Exact complete mathematical result already forwarded with matching native
 * RGB/CCT. Explicit source frame is mandatory; no physical image-frame claim. */
struct talkman_applied_wb_full {
 uint32_t version,profile,session,frame,sequence,windows_mode,output_bytes,lsc_gain_q8; /* formerly reserved; zero if unavailable */
 uint64_t epoch,source_us,forwarded_us;
 uint8_t original_output[113],padding[7];
};
_Static_assert(sizeof(struct talkman_applied_wb_full)==176,"complete forwarded WB v1");
int talkman_awb_applied_full_v1(unsigned profile,uint32_t session,uint32_t source_frame,
 const float gains[3],uint32_t cct,struct talkman_applied_wb_full *out);
static inline int talkman_awb_applied_full_lookup(unsigned profile,uint32_t session,uint32_t source_frame,
 const float gains[3],uint32_t cct,struct talkman_applied_wb_full *out){
 if(!out)return 1;memset(out,0,sizeof(*out));
 void *h=dlopen("/vendor/lib/libtalkman_windows_awb.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 1;
 int(*get)(unsigned,uint32_t,uint32_t,const float *,uint32_t,struct talkman_applied_wb_full *)=dlsym(h,"talkman_awb_applied_full_v1");
 int status=get?get(profile,session,source_frame,gains,cct,out):1;dlclose(h);return status;
}
/* Match the actually forwarded native gains AND CCT in a live sensor/session.
 * This is a bounded current-update match, not an exact applied sensor frame.
 * No module is loaded if the live AWB bridge is absent. */
static inline int talkman_awb_applied_lookup(unsigned profile,uint32_t session,const float gains[3],uint32_t cct,struct talkman_applied_wb *out){
 void *h=dlopen("/vendor/lib/libtalkman_windows_awb.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 1;
 int(*get)(unsigned,uint32_t,const float *,uint32_t,struct talkman_applied_wb *)=dlsym(h,"talkman_awb_applied_v1");
 int status=get?get(profile,session,gains,cct,out):1;dlclose(h);return status;
}
#endif
