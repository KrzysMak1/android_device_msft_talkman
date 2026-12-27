/* Compile each real endpoint in its own translation unit, as on Android. */
#define _GNU_SOURCE
#include <stdint.h>
#ifdef AWB
int __system_property_set(const char *,const char *);
#include "../windows_awb/windows_awb_bridge.c"
void awb_send(unsigned frame)
{
    struct talkman_awb_reply r = {.frame=frame, .sequence=17};
    struct talkman_awb_compact_reply full = {.magic=TALKMAN_AWB_COMPACT_MAGIC, .output_bytes=113};
    struct talkman_gamma_reply gamma = {.frame=frame, .sequence=17};
    full.original_output[0] = 45;
    gamma.byte_curve[253] = 123;
    uint64_t now = now_us();
    publish_3a_live(0, &r, &full, &gamma, 1, now, now);
}
#else
/* Only the unused sensor_open_lib platform ABI is ARM32-specific. */
#define DUCATI_CLARK_ABI_H
struct ducati_sensor_lib {
    struct { float min_gain, max_analog_gain, max_gain; uint32_t max_linecount; } aec;
    struct { uint32_t margin; } exposure_addresses;
};
#include "../windows_aec/aec_live.c"
void still_send(const struct talkman_front_still *s) { publish_still(0, s); }
#endif
