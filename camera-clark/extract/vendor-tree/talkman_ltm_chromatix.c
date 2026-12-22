/* SPDX-License-Identifier: Apache-2.0
 * Original talkman code. The chromatix block it adjusts is Motorola Clark mm-camera tuning data;
 * it is not stored here but pulled in at build time with .incbin from the extracted
 * proprietary/vendor/lib/libchromatix_mot_imx230_*.so (see docs/EXTRACT.md). */
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/system_properties.h>
#ifdef __ANDROID__
#include <android/log.h>
#define ISP_LOG(...) __android_log_print(ANDROID_LOG_INFO, "TalkmanISPChromatix", __VA_ARGS__)
#elif defined(TALKMAN_ISP_HOST_LOG)
#define ISP_LOG(...) TALKMAN_ISP_HOST_LOG(__VA_ARGS__)
#else
#define ISP_LOG(...) ((void)0)
#endif

#ifndef TALKMAN_ISP_NAME
#define TALKMAN_ISP_NAME "legacy"
#endif
#ifndef TALKMAN_ISP_REAR
#define TALKMAN_ISP_REAR 1
#endif
#ifndef TALKMAN_ISP_LTM_LEGACY
#define TALKMAN_ISP_LTM_LEGACY 1
#endif
#ifndef TALKMAN_ISP_VIDEO
#define TALKMAN_ISP_VIDEO 0
#endif

extern unsigned char talkman_chromatix_data[0xe854];
static pthread_once_t init = PTHREAD_ONCE_INIT;

static char isp_prop_digit(const char *key)
{
    char value[PROP_VALUE_MAX] = {0};
    return __system_property_get(key, value) == 1 ? value[0] : 0;
}

static int isp_prop_on(const char *key)
{
    return isp_prop_digit(key) == '1';
}

static void configure_ltm(void)
{
#if TALKMAN_ISP_LTM_LEGACY
    if (isp_prop_on("persist.vendor.camera.talkman.re16.ltmwin"))
        return;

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
#endif
}

static void configure_bpc44(void)
{
    const char mode = isp_prop_digit("persist.vendor.camera.talkman.re16.bpc44");
    if (mode == '1') {
#if TALKMAN_ISP_LTM_LEGACY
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
#endif
        return;
    }
    if (mode != '2')
        return;

    /* N1 Task 6: Windows VFE_10100003 dynamic AutoTuner BPC_s6 (0x476b08) +
     * BCC_s6 (0x471500) from DCC 0006/10 on BOTH cameras (0AEACA05 rear, 0A214001 front).
     * BPC offsets=[20]*8 (0x00140014), BCC offsets=[80]*8 (0x00500050, 4x higher!).
     * Rear VF/snapshot: gain 1.0..4.0 -> Fmin/Fmax [50,77]->[61,66] (FNV 70f217f6/e87644f6).
     * Rear video & Front VF/video: gain 1.0..16.0 -> [50,77]->[62,65] (FNV 6b80b9cf/286ea6cf).
     * Note: Clark 2-endpoint gain interpolation (not full 2D gain+exp per-frame AutoTuner). */
    const int rear_vf = (TALKMAN_ISP_REAR && !TALKMAN_ISP_VIDEO);
    const uint32_t gain_end = rear_vf ? 0x40800000u : 0x41800000u; /* 4.0f vs 16.0f */
    const uint32_t fword    = rear_vf ? 0x423d4d32u : 0x413e4d32u; /* [50,77,61,66] vs [50,77,62,65] */
    const uint32_t enable   = 1u;
    const uint32_t dyn_bpc44[14] = {
        1u, 0x3f800000u, gain_end, 250u, 380u, fword,
        0x00140014u, 0x00140014u, 0x00140014u, 0x00140014u,
        0x00140014u, 0x00140014u, 0x00140014u, 0x00140014u,
    };
    const uint32_t dyn_bcc44[14] = {
        1u, 0x3f800000u, gain_end, 250u, 380u, fword,
        0x00500050u, 0x00500050u, 0x00500050u, 0x00500050u,
        0x00500050u, 0x00500050u, 0x00500050u, 0x00500050u,
    };
    memcpy(talkman_chromatix_data + 0x3c90, &enable, sizeof(enable));
    memcpy(talkman_chromatix_data + 0x3c98, dyn_bpc44, sizeof(dyn_bpc44));
    memcpy(talkman_chromatix_data + 0x3cd0, &enable, sizeof(enable));
    memcpy(talkman_chromatix_data + 0x3cd8, dyn_bcc44, sizeof(dyn_bcc44));
    ISP_LOG("RE16_BPC44_DYN profile=%s rear=%d video=%d fword=%08x bpc_off=20 bcc_off=80",
            TALKMAN_ISP_NAME, TALKMAN_ISP_REAR, TALKMAN_ISP_VIDEO, fword);
}

/* N1 Task 1: Windows qccamcore8992.sys VFE_10100003 ABF_s6 (0x47697c) executes
 * unconditional `bic [r1,#4], #1` (enabled=0) on both rear (0AEACA05) and front
 * (0A214001). Clark libmmcamera_isp_sub_module.so case 5 (0x575a..0x5768) enables
 * ABF44 if EITHER chromatix+0x5a4 (abf3_enable) > 0 OR chromatix+0x58 (abf2_enable) >= 1. */
static void configure_abfoff(void)
{
    if (!isp_prop_on("persist.vendor.camera.talkman.re16.abfoff"))
        return;

    const uint32_t zero = 0u;
    memcpy(talkman_chromatix_data + 0x0058, &zero, sizeof(zero));
    memcpy(talkman_chromatix_data + 0x05a4, &zero, sizeof(zero));
    ISP_LOG("RE16_ABFOFF profile=%s rear=%d abf2=0 abf3=0",
            TALKMAN_ISP_NAME, TALKMAN_ISP_REAR);
}

/* N1 Task 2: Windows qccamcore8992.sys ColorConv_s6 (0x471788) cspace=0 (BT.601
 * full-range): neutral chroma [0.5, 0.5, -0.338, -0.338, 0.5, 0.5, -0.162, -0.162],
 * cbcr_off=[128,128], y=[0.299, 0.587, 0.114], y_off=0 (52 B, exact match to
 * Unicorn Path A and qccamrearsensor@0x502f8). Removes Motorola +/-4% bias
 * (0.48/0.52) across all 6 normal chroma_enhan40 matrices (0x6704..0x683b) on rear. */
static void configure_colorconv(void)
{
#if TALKMAN_ISP_REAR
    if (!isp_prop_on("persist.vendor.camera.talkman.re16.colorconv"))
        return;

    static const uint32_t win_cc_bt601_full[13] = {
        0x3f000000u, 0x3f000000u, 0xbead0e56u, 0xbead0e56u,
        0x3f000000u, 0x3f000000u, 0xbe25e354u, 0xbe25e354u,
        0x00800080u, 0x3e991687u, 0x3f1645a2u, 0x3de978d5u,
        0x00000000u,
    };
    unsigned changed = 0u;
    for (unsigned i = 0u; i < 6u; ++i) {
        unsigned off = 0x6704u + i * 0x34u;
        if (memcmp(talkman_chromatix_data + off, win_cc_bt601_full, sizeof(win_cc_bt601_full)) != 0) {
            memcpy(talkman_chromatix_data + off, win_cc_bt601_full, sizeof(win_cc_bt601_full));
            ++changed;
        }
    }
    (void)changed;
    ISP_LOG("RE16_COLORCONV profile=%s mode=bt601_full sets=6 changed=%u",
            TALKMAN_ISP_NAME, changed);
#endif
}

/* N1 Task 3: Windows qccamcore8992.sys VFE_10100003 Demosaic_s4 (0x46dd90, s6=NOOP)
 * exact 376 B (0x178 B, FNV-1a 0x5e078823) demosaic3_config_type for BOTH cameras.
 * Verified in Clark libmmcamera_isp_demosaic44.so (0x10f4..0x1430): reads chromatix
 * +0x3d2c..+0x3ea3 (376 B). Replaces lk=[+3]*9+[-2]*9 -> [+12]*9+[-8]*9 and
 * classifier/noise_level=[1,1] -> [4,4] in both norm (+0x3e64) and low (+0x3e84). */
static void configure_demosaic(void)
{
    if (!isp_prop_on("persist.vendor.camera.talkman.re16.demosaic"))
        return;

    /* static const uint32_t win_demosaic3[94]: read out of your own Windows files by
     * extract/wingen.py; not stored in the repository, see docs/EXTRACT.md. */
#include "talkman_isp_demosaic_data.h"
    const uint32_t enable = 1u;
    memcpy(talkman_chromatix_data + 0x3d10, &enable, sizeof(enable));
    memcpy(talkman_chromatix_data + 0x3d2c, win_demosaic3, sizeof(win_demosaic3));
    ISP_LOG("RE16_DEMOSAIC profile=%s rear=%d bytes=376 fnv=5e078823",
            TALKMAN_ISP_NAME, TALKMAN_ISP_REAR);
}

/* N1 Task 4: Windows VFE_10100003 disables ChromaSuppress40 (0x4771bc/0x477208,
 * CNS 0006/14 all zeros), MCE40 (0x475f14) and SCE40 (0x46e03c) on both cameras.
 * Clark libmmcamera_isp_sub_module.so (0x580c..0x581c) reads chromatix enable bits:
 *   +0x6a20 (ID 24 ChromaSuppress40), +0x6a28 (ID 25 MCE40), +0x6a84 (ID 26 SCE40).
 * Hardware SCE40 override (needed because sce40_set_chromatix_ptr forces enable=1
 * when sce_factor==0) is guarded in isp_re16_ioctl.h only when re16.vibrance==0. */
static void configure_chromaoff(void)
{
    if (!isp_prop_on("persist.vendor.camera.talkman.re16.chromaoff"))
        return;

    const uint32_t zero = 0u;
    memcpy(talkman_chromatix_data + 0x6a20, &zero, sizeof(zero));
    memcpy(talkman_chromatix_data + 0x6a28, &zero, sizeof(zero));
    memcpy(talkman_chromatix_data + 0x6a84, &zero, sizeof(zero));
    ISP_LOG("RE16_CHROMAOFF profile=%s rear=%d cs=0 mce=0 sce=0",
            TALKMAN_ISP_NAME, TALKMAN_ISP_REAR);
}

/* N1 Task 5: Windows VFE_10100003 LTM_s4 (0x4747e0: bics #1, s6=NOOP) and
 * OverrideLTM (0x52e608..0x52e6b4: SetOverrideModuleEnable(0x81500021, 1, 0))
 * disable VFE LTM44 in normal VF/video on both cameras. Clark checks BOTH
 * chromatix+0xe7ac (isp_sub_module_util_configure_from_chromatix_bit case 19)
 * and chromatix+0xe49c (ltm44_handle_set_chromatix_ptr). Keeps legacy winltm
 * completely unchanged when re16.ltmwin=0. */
static void configure_ltmwin(void)
{
    if (!isp_prop_on("persist.vendor.camera.talkman.re16.ltmwin"))
        return;

    const uint32_t zero = 0u;
    memcpy(talkman_chromatix_data + 0xe49c, &zero, sizeof(zero));
    memcpy(talkman_chromatix_data + 0xe7ac, &zero, sizeof(zero));
    ISP_LOG("RE16_LTMWIN profile=%s rear=%d mode=off e49c=0 e7ac=0",
            TALKMAN_ISP_NAME, TALKMAN_ISP_REAR);
}

static void configure_chromatix(void)
{
    configure_ltm();
    configure_bpc44();
    configure_abfoff();
    configure_colorconv();
    configure_demosaic();
    configure_chromaoff();
    configure_ltmwin();
}

__attribute__((visibility("default")))
void *load_chromatix(void)
{
    pthread_once(&init, configure_chromatix);
    return talkman_chromatix_data;
}
