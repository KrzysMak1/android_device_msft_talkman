/* re16.asfds: the fifth ASF 9x9 filter when the total scale is below 0.7.
 *
 * Windows (qccamcore8992.sys, packer 0x5091bc) replaces that filter with a fixed one when
 * m_dsRatio = 1 / (VFE ratio * CPP ratio) is below 0.7 (0x508564). The Clark CPP module keeps
 * the same quantity as hw_params vfe_scale * cpp_scale (input / output, the value its own
 * sharpness factor uses, cpp_params_calculate_scalor_adj_ratio 0x18528), so it is below 0.7
 * only when the frame is enlarged more than 1.43x (digital zoom). The module never replaces
 * the filter.
 *
 * The replacement is written to the per-frame copy that cpp_params_create_frame_info makes of
 * hw_params (memcpy of +0x280 to +0x2e4), so cpp_create_frame_message_1_8 packs it like any
 * other filter and the stored tuning stays as it was. Offsets are those of
 * libmmcamera2_cpp_module.so with the build id checked by the caller.
 *
 * The two filters are Microsoft data: extract/wintables.py writes them from your own Windows
 * files into talkman_asf_ds_data.h. Without that file this code never changes anything. */
#ifndef TALKMAN_CPP_ASFDS_H
#define TALKMAN_CPP_ASFDS_H
#include <stdint.h>
#include <string.h>

/* The host test defines its own synthetic tables before including this header. */
#if !defined(TALKMAN_ASF_DS_DATA) && __has_include("talkman_asf_ds_data.h")
#include "talkman_asf_ds_data.h"
#define TALKMAN_ASF_DS_DATA 1
#endif

enum {
    TKD_ASFDS_HW_MAP_IN_WIDTH = 0x1088,  /* CPP input width, height */
    TKD_ASFDS_HW_MAP_IN_HEIGHT = 0x108c,
    TKD_ASFDS_HW_OUT_WIDTH = 0x10c0,
    TKD_ASFDS_HW_OUT_HEIGHT = 0x10c4,
    TKD_ASFDS_HW_ISP_WIDTH_MAP = 0x317c, /* sensor side width, height behind the VFE output */
    TKD_ASFDS_HW_ISP_HEIGHT_MAP = 0x3180,
    TKD_ASFDS_HW_VFE_SCALE = 0x31f0,
    TKD_ASFDS_HW_CPP_SCALE = 0x31f4,
    TKD_ASFDS_HW_FILTER = 0x41c,         /* 15 x int16, fifth 9x9 filter */
    TKD_ASFDS_FRAME_FILTER = 0x480,      /* its copy in the frame description */
    TKD_ASFDS_FILTER_BYTES = 30,
};

enum tkd_asfds_result {
    TKD_ASFDS_APPLIED,
    TKD_ASFDS_NOT_SCALED,     /* total scale is 0.7 or more */
    TKD_ASFDS_NO_DATA,        /* built without talkman_asf_ds_data.h */
    TKD_ASFDS_SCALE_UNKNOWN,  /* a scale or a size behind it is not set */
    TKD_ASFDS_OTHER_FILTER,   /* not one of the Windows tuned filters: left alone */
};

static inline uint32_t tkd_asfds_word(const uint8_t *p, size_t offset)
{
    uint32_t value;
    memcpy(&value, p + offset, sizeof(value));
    return value;
}

/* Returns what was decided; *ratio is Windows' m_dsRatio when it could be computed. */
static enum tkd_asfds_result tkd_asfds_apply(const uint8_t *hw, uint8_t *frame, float *ratio)
{
    *ratio = 0.f;
#ifndef TALKMAN_ASF_DS_DATA
    (void)hw;
    (void)frame;
    return TKD_ASFDS_NO_DATA;
#else
    float vfe, cpp;
    memcpy(&vfe, hw + TKD_ASFDS_HW_VFE_SCALE, sizeof(vfe));
    memcpy(&cpp, hw + TKD_ASFDS_HW_CPP_SCALE, sizeof(cpp));
    /* The module stores 1.0 for a scale it cannot compute, so require the sizes too. */
    if (!tkd_asfds_word(hw, TKD_ASFDS_HW_MAP_IN_WIDTH) || !tkd_asfds_word(hw, TKD_ASFDS_HW_MAP_IN_HEIGHT) ||
        !tkd_asfds_word(hw, TKD_ASFDS_HW_OUT_WIDTH) || !tkd_asfds_word(hw, TKD_ASFDS_HW_OUT_HEIGHT) ||
        !tkd_asfds_word(hw, TKD_ASFDS_HW_ISP_WIDTH_MAP) || !tkd_asfds_word(hw, TKD_ASFDS_HW_ISP_HEIGHT_MAP) ||
        !(vfe > 0.f && vfe < 64.f) || !(cpp > 0.f && cpp < 64.f))
        return TKD_ASFDS_SCALE_UNKNOWN;
    *ratio = vfe * cpp;
    if (!((double)*ratio < 0.7))
        return TKD_ASFDS_NOT_SCALED;
    /* The frame copy must be the stored filter, and that filter one the Windows tuning has. */
    if (memcmp(hw + TKD_ASFDS_HW_FILTER, frame + TKD_ASFDS_FRAME_FILTER, TKD_ASFDS_FILTER_BYTES))
        return TKD_ASFDS_OTHER_FILTER;
    for (size_t i = 0; i < sizeof(talkman_asf_tuned_filters) / sizeof(talkman_asf_tuned_filters[0]); i++) {
        if (memcmp(frame + TKD_ASFDS_FRAME_FILTER, talkman_asf_tuned_filters[i], TKD_ASFDS_FILTER_BYTES))
            continue;
        memcpy(frame + TKD_ASFDS_FRAME_FILTER, talkman_asf_ds_filter, TKD_ASFDS_FILTER_BYTES);
        return TKD_ASFDS_APPLIED;
    }
    return TKD_ASFDS_OTHER_FILTER;
#endif
}
#endif
