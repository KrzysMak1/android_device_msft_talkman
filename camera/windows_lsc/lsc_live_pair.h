#ifndef TALKMAN_LSC_LIVE_PAIR_H
#define TALKMAN_LSC_LIVE_PAIR_H
#include <stdint.h>

static inline uint32_t talkman_lsc_pair_gain(uint32_t analog, uint32_t digital)
{
 if(analog<256||analog>2048||digital<256||digital>UINT16_MAX)return 0;
 uint32_t gain=(analog*digital)>>8;
 return gain<=UINT16_MAX?gain:0;
}

static inline int talkman_lsc_pair_fresh(int enabled,uint32_t gain,uint64_t source,uint64_t now)
{
 return enabled&&gain&&source&&now>=source&&now-source<=250000u;
}
/* A library's last programmed gain may still belong to a prior stream. */
static inline int talkman_lsc_start_native_gain(uint64_t registered,uint64_t now,int live_wb)
{
 return !live_wb&&registered&&now>=registered&&now-registered<750000u;
}
#endif
