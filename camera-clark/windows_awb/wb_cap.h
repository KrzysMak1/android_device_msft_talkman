#ifndef TALKMAN_WB_CAP_H
#define TALKMAN_WB_CAP_H
#include <stdint.h>
#include <string.h>
#include <sys/system_properties.h>

#define TALKMAN_WB_CAP_PROP "persist.vendor.camera.talkman.re16.wbcap"
/* Windows qccamcore8992 0x4fb984 (SoC 251 -> platform 20),
 * 0x538884 (0x41ffeb85), 0x445dd0, 0x451c52 -> CNips3A+0x330.
 * 0x452354..60 truncates to Q8 for argument 8 of 0x4977b8.
 * This is the ISP WB40 capability, independent of the sensor's AG limit. */
#define TALKMAN_WB_MSM8992_Q8 ((uint32_t)(31.99f*256.f))
static inline uint32_t talkman_wb_cap(int integrated_ae)
{
    char v[PROP_VALUE_MAX]={0};
    if (__system_property_get("persist.vendor.camera.talkman.re16.srgb",v)!=1 || v[0]!='1')
        return 256;
    if (__system_property_get(TALKMAN_WB_CAP_PROP,v)==1 && v[0]=='1' &&
        __system_property_get("ro.board.platform",v)==7 && !strcmp(v,"msm8992"))
        return TALKMAN_WB_MSM8992_Q8;
    return integrated_ae ? 256u : 4096u;
}
static inline int talkman_wb_cap_valid(uint32_t cap)
{
    return (cap>=256 && cap<=4096) ||
           (cap==TALKMAN_WB_MSM8992_Q8 && talkman_wb_cap(0)==cap);
}
#endif
