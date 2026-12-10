/* SPDX-License-Identifier: Apache-2.0
 * Original talkman code. The chromatix block it adjusts is Motorola Clark mm-camera tuning data;
 * it is not stored here but pulled in at build time with .incbin from the extracted
 * proprietary/vendor/lib/libchromatix_mot_imx230_*.so (see docs/EXTRACT.md). */
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/system_properties.h>

extern unsigned char talkman_chromatix_data[0xe854];
static pthread_once_t init = PTHREAD_ONCE_INIT;

static void configure_ltm(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("persist.camera.talkman.winltm", value);
    if (strcmp(value, "1") != 0)
        return;

    const uint32_t enabled_b = 1;
    const float weight_a = 1.f;
    const uint32_t set_a[] = {
        1, 256, 461, 4096, 5, 20, 0x3e991687, 0x3f1645a2, 0x3de978d5,
        0, 0x3f333333, 0x42000000, 1,
    };
    const uint32_t set_b[] = {
        0, 320, 461, 4096, 5, 20, 0x3e991687, 0x3f1645a2, 0x3de978d5,
        0, 0x3f333333, 0x42000000, 1,
    };
    memcpy(talkman_chromatix_data + 0x114a0 - 0x3004, &enabled_b, sizeof(enabled_b));
    memcpy(talkman_chromatix_data + 0x114cc - 0x3004, &weight_a, sizeof(weight_a));
    memcpy(talkman_chromatix_data + 0x114d4 - 0x3004, set_b, sizeof(set_b));
    memcpy(talkman_chromatix_data + 0x117b0 - 0x3004, set_a, sizeof(set_a));
}

__attribute__((visibility("default")))
void *load_chromatix(void)
{
    pthread_once(&init, configure_ltm);
    return talkman_chromatix_data;
}
