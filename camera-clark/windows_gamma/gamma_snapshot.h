#ifndef TALKMAN_GAMMA_SNAPSHOT_H
#define TALKMAN_GAMMA_SNAPSHOT_H
#include <stdint.h>
#include <dlfcn.h>
#include "gamma_protocol.h"
/* Source-statistics frame, not an invented physical applied-frame tag. */
struct talkman_gamma_snapshot {
 uint32_t version,profile,session,frame,generation,analog_q8,digital_q8,reserved;
 uint64_t source_us;
 uint16_t rgb_vfe[768];
};
_Static_assert(sizeof(struct talkman_gamma_snapshot)==1576,"gamma snapshot v1");
static inline int talkman_gamma_lookup(unsigned profile,uint32_t session,
 uint64_t components,struct talkman_gamma_snapshot *out){
 void *h=dlopen("/vendor/lib/libtalkman_windows_awb.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 1;
 int(*get)(unsigned,uint32_t,uint64_t,struct talkman_gamma_snapshot *)=dlsym(h,"talkman_gamma_latest_v1");
 int status=get?get(profile,session,components,out):1;dlclose(h);return status;
}
#endif
