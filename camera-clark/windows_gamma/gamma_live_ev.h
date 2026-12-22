#ifndef TALKMAN_GAMMA_LIVE_EV_H
#define TALKMAN_GAMMA_LIVE_EV_H
#include <sys/system_properties.h>

static inline int talkman_gamma_live_ev_enabled(void)
{
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.vendor.camera.talkman.re16.gammaev",value);
 return value[0]=='1'&&!value[1];
}

static inline int talkman_gamma_ev_matches(int sixths,float ev)
{
 return sixths>=-18&&sixths<=18&&ev==(float)sixths/6.f;
}
#endif
