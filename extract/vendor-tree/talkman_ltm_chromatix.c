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

static void configure_bpc44(void)
{
    char value[PROP_VALUE_MAX] = {0};
    if (__system_property_get("persist.vendor.camera.talkman.re16.bpc44", value) != 1 ||
        value[0] != '1')
        return;

    /* Verified Windows qccamrearsensor_primarySMIApp8992.sys @ 0x502f8 (59476 B
     * common ISP Chromatix) + Clark libmmcamera_isp_bpc44.so disassembly:
     * BPC44 (+0x3c98..+0x3ccf) and paired BCC44 (+0x3cd8..+0x3d0f).
     * control=1 (gain), gain=4.0..4.2, lux=354..394,
     * BPC fmin/fmax=[32,96,32,64], BCC fmin/fmax=[32,96,32,96],
     * normal & lowlight hot/cold offsets=(20,2)x4. */
    static const uint32_t win_bpc44[14] = {
        1u, 0x40800000u, 0x40866666u, 354u, 394u,
        0x40206020u,
        0x00020014u, 0x00020014u, 0x00020014u, 0x00020014u,
        0x00020014u, 0x00020014u, 0x00020014u, 0x00020014u,
    };
    static const uint32_t win_bcc44[14] = {
        1u, 0x40800000u, 0x40866666u, 354u, 394u,
        0x60206020u,
        0x00020014u, 0x00020014u, 0x00020014u, 0x00020014u,
        0x00020014u, 0x00020014u, 0x00020014u, 0x00020014u,
    };
    memcpy(talkman_chromatix_data + 0x3c98, win_bpc44, sizeof(win_bpc44));
    memcpy(talkman_chromatix_data + 0x3cd8, win_bcc44, sizeof(win_bcc44));
}

static void configure_chromatix(void)
{
    configure_ltm();
    configure_bpc44();
}

__attribute__((visibility("default")))
void *load_chromatix(void)
{
    pthread_once(&init, configure_chromatix);
    return talkman_chromatix_data;
}
