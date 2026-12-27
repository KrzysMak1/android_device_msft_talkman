/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * talkman: writes the input LUT, the polynomial PCC and the output LUT of the MDSS DSPP with
 * MSMFB_MDP_PP. All values are computed in Java (LumiaColourMath); this only packs them.
 * The kernel keeps them and programs them again after the panel was off.
 */
#define LOG_TAG "LumiaColourJni"

#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <log/log.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>

#include <linux/msm_mdp.h>

namespace {

constexpr int kTerms = 11;
constexpr int kIgcEntries = 256;
constexpr int kSegments = 16;
constexpr int kAdLutEntries = 33;
constexpr int kAdInitParamCount = 14;
constexpr int kAdCfgParamCount = 11;

// The descriptor stays open: closing the last user of fb0 would blank the panel.
int fbFd() {
    static int fd = -1;
    if (fd < 0) fd = open("/dev/graphics/fb0", O_RDWR | O_CLOEXEC);
    return fd;
}

int send(msmfb_mdp_pp* pp, const char* what) {
    const int fd = fbFd();
    if (fd < 0 || ioctl(fd, MSMFB_MDP_PP, pp) < 0) {
        const int err = errno;
        ALOGE("%s failed: %s", what, strerror(err));
        return -err;
    }
    return 0;
}

void fillRow(mdp_pcc_coeff* row, const jlong* v) {
    // register widths: constant 16, linear 18, second order 28, third order 40 (two words) bits
    row->c = static_cast<uint32_t>(v[0]) & 0xffff;
    row->r = static_cast<uint32_t>(v[1]) & 0x3ffff;
    row->g = static_cast<uint32_t>(v[2]) & 0x3ffff;
    row->b = static_cast<uint32_t>(v[3]) & 0x3ffff;
    row->rg = static_cast<uint32_t>(v[4]) & 0x0fffffff;
    row->gb = static_cast<uint32_t>(v[5]) & 0x0fffffff;
    row->rb = static_cast<uint32_t>(v[6]) & 0x0fffffff;
    row->rr = static_cast<uint32_t>(v[7]) & 0x0fffffff;
    row->gg = static_cast<uint32_t>(v[8]) & 0x0fffffff;
    row->bb = static_cast<uint32_t>(v[9]) & 0x0fffffff;
    // rgb_0 is the 8 bit register with bits 39..32, rgb_1 has the low 32 bits: on the phone
    // 0xfffffe55 written to rgb_0 reads back as 0x55. Swapped, blue goes to 0 (yellow screen).
    row->rgb_0 = static_cast<uint32_t>(v[10] >> 32) & 0xff;
    row->rgb_1 = static_cast<uint32_t>(v[10]);
}

// regs: 3 output channels x 11 terms; null switches the PCC off.
jint setPcc(JNIEnv* env, jclass, jlongArray regs) {
    msmfb_mdp_pp pp;
    memset(&pp, 0, sizeof(pp));
    pp.op = mdp_op_pcc_cfg;
    mdp_pcc_cfg_data& cfg = pp.data.pcc_cfg_data;
    cfg.block = MDP_LOGICAL_BLOCK_DISP_0;
    cfg.ops = MDP_PP_OPS_WRITE | MDP_PP_OPS_DISABLE;
    if (regs != nullptr) {
        if (env->GetArrayLength(regs) != 3 * kTerms) return -EINVAL;
        jlong v[3 * kTerms];
        env->GetLongArrayRegion(regs, 0, 3 * kTerms, v);
        fillRow(&cfg.r, v);
        fillRow(&cfg.g, v + kTerms);
        fillRow(&cfg.b, v + 2 * kTerms);
        cfg.ops = MDP_PP_OPS_WRITE | MDP_PP_OPS_ENABLE;
    }
    return send(&pp, "PCC");
}

// igc: 256 12-bit values (same for all channels); olut: 3 channels x 16 segments x
// {x_start, slope, offset}. Both null switches the two LUTs off.
jint setLuts(JNIEnv* env, jclass, jintArray igc, jintArray olut) {
    const bool enable = igc != nullptr && olut != nullptr;
    uint32_t c0c1[kIgcEntries] = {};
    uint32_t c2[kIgcEntries] = {};
    mdp_ar_gc_lut_data gc[3][kSegments] = {};
    if (enable) {
        if (env->GetArrayLength(igc) != kIgcEntries ||
            env->GetArrayLength(olut) != 3 * kSegments * 3) {
            return -EINVAL;
        }
        jint in[kIgcEntries];
        env->GetIntArrayRegion(igc, 0, kIgcEntries, in);
        for (int i = 0; i < kIgcEntries; i++) {
            const uint32_t v = static_cast<uint32_t>(in[i]) & 0xfff;
            c0c1[i] = v | v << 16;
            c2[i] = v;
        }
        jint seg[3 * kSegments * 3];
        env->GetIntArrayRegion(olut, 0, 3 * kSegments * 3, seg);
        for (int ch = 0; ch < 3; ch++) {
            for (int i = 0; i < kSegments; i++) {
                const jint* s = seg + (ch * kSegments + i) * 3;
                gc[ch][i].x_start = static_cast<uint32_t>(s[0]) & 0xfff;
                gc[ch][i].slope = static_cast<uint32_t>(s[1]) & 0x7fff;
                gc[ch][i].offset = static_cast<uint32_t>(s[2]) & 0x7fff;
            }
        }
    }

    msmfb_mdp_pp pp;
    memset(&pp, 0, sizeof(pp));
    pp.op = mdp_op_lut_cfg;
    pp.data.lut_cfg_data.lut_type = mdp_lut_igc;
    mdp_igc_lut_data& in = pp.data.lut_cfg_data.data.igc_lut_data;
    in.block = MDP_LOGICAL_BLOCK_DISP_0;
    in.len = kIgcEntries;
    in.ops = enable ? MDP_PP_OPS_WRITE | MDP_PP_OPS_ENABLE : MDP_PP_OPS_DISABLE;
    in.c0_c1_data = c0c1;
    in.c2_data = c2;
    const int first = send(&pp, "input LUT");
    if (enable && first != 0) return first; // no output LUT without the input LUT

    memset(&pp, 0, sizeof(pp));
    pp.op = mdp_op_lut_cfg;
    pp.data.lut_cfg_data.lut_type = mdp_lut_pgc;
    mdp_pgc_lut_data& out = pp.data.lut_cfg_data.data.pgc_lut_data;
    out.block = MDP_LOGICAL_BLOCK_DISP_0 | MDSS_PP_DSPP_CFG;
    out.flags = enable ? MDP_PP_OPS_WRITE | MDP_PP_OPS_ENABLE : MDP_PP_OPS_DISABLE;
    out.num_r_stages = out.num_g_stages = out.num_b_stages = kSegments;
    out.r_data = gc[0];
    out.g_data = gc[1];
    out.b_data = gc[2];
    const int second = send(&pp, "output LUT");
    return first != 0 ? first : second;
}

// Programs MDP5 DSPP PA_V2 global Hue/Saturation/Value/Contrast on the primary display (both
// mixers of the split display). Always sets MDP_PP_OPS_WRITE because pp_pa_v2_config() only
// updates pp_sts->pa_sts when MDP_PP_OPS_WRITE is set.
jint setPa(JNIEnv*, jclass, jboolean enable, jint hue, jint sat, jint val, jint cont) {
    msmfb_mdp_pp pp;
    memset(&pp, 0, sizeof(pp));
    pp.op = mdp_op_pa_v2_cfg;
    mdp_pa_v2_cfg_data& cfg = pp.data.pa_v2_cfg_data;
    cfg.block = MDP_LOGICAL_BLOCK_DISP_0 | MDSS_PP_DSPP_CFG;
    mdp_pa_v2_data& d = cfg.pa_v2_data;
    const uint32_t globalEn = MDP_PP_PA_HUE_ENABLE | MDP_PP_PA_SAT_ENABLE |
                              MDP_PP_PA_VAL_ENABLE | MDP_PP_PA_CONT_ENABLE;
    const uint32_t globalMask = MDP_PP_PA_HUE_MASK | MDP_PP_PA_SAT_MASK |
                                MDP_PP_PA_VAL_MASK | MDP_PP_PA_CONT_MASK;
    if (enable) {
        d.flags = MDP_PP_OPS_WRITE | MDP_PP_OPS_ENABLE | globalEn | globalMask;
        d.global_hue_adj = static_cast<uint32_t>(hue) & 0xfff;
        d.global_sat_adj = static_cast<uint32_t>(sat) & 0xff;
        d.global_val_adj = static_cast<uint32_t>(val) & 0xff;
        d.global_cont_adj = static_cast<uint32_t>(cont) & 0xff;
    } else {
        // NOT 1:1 with Windows: qcdxkm8994.sys leaves DSPP_OP_PA_EN set with (0,0,0,0) when
        // oempanel.sys sends bEnable=0; here we zero the registers and disable PA_EN cleanly.
        d.flags = MDP_PP_OPS_WRITE | MDP_PP_OPS_DISABLE | globalEn;
    }
    return send(&pp, "PA");
}

// Programs or disables Apical Assertive Display (AD) on the primary display via mdp_op_ad_cfg.
// Always uses MDSS_AD_MODE_AUTO_STR + MDSS_AD_BL_CTRL_MODE_DIS so AD never modifies backlight.
jint setAdConfig(JNIEnv* env, jclass, jboolean enable, jintArray asymLut, jintArray colorCorrLut,
                 jintArray alCalibLut, jintArray initParams, jintArray cfgParams) {
    msmfb_mdp_pp pp;
    if (!enable) {
        memset(&pp, 0, sizeof(pp));
        pp.op = mdp_op_ad_cfg;
        pp.data.ad_init_cfg.ops = MDP_PP_OPS_DISABLE;
        return send(&pp, "AD disable");
    }
    if (asymLut == nullptr || colorCorrLut == nullptr || alCalibLut == nullptr ||
        initParams == nullptr || cfgParams == nullptr) {
        return -EINVAL;
    }
    if (env->GetArrayLength(asymLut) != kAdLutEntries ||
        env->GetArrayLength(colorCorrLut) != kAdLutEntries ||
        env->GetArrayLength(alCalibLut) != kAdLutEntries ||
        env->GetArrayLength(initParams) != kAdInitParamCount ||
        env->GetArrayLength(cfgParams) != kAdCfgParamCount) {
        return -EINVAL;
    }

    jint asym[kAdLutEntries];
    jint cc[kAdLutEntries];
    jint al[kAdLutEntries];
    jint ip[kAdInitParamCount];
    jint cp[kAdCfgParamCount];
    env->GetIntArrayRegion(asymLut, 0, kAdLutEntries, asym);
    env->GetIntArrayRegion(colorCorrLut, 0, kAdLutEntries, cc);
    env->GetIntArrayRegion(alCalibLut, 0, kAdLutEntries, al);
    env->GetIntArrayRegion(initParams, 0, kAdInitParamCount, ip);
    env->GetIntArrayRegion(cfgParams, 0, kAdCfgParamCount, cp);

    // NOT 1:1 with Windows: Linux MDSS requires 256-entry bl_lin/bl_lin_inv and 33-entry
    // bl_att_lut even with MDSS_AD_BL_CTRL_MODE_DIS. Pass identity linearization and unity
    // attenuation (0xfff) so backlight is never altered even on fallback paths.
    uint32_t blLin[AD_BL_LIN_LEN];
    uint32_t blAtt[AD_BL_ATT_LUT_LEN];
    for (int i = 0; i < AD_BL_LIN_LEN; i++) {
        blLin[i] = static_cast<uint32_t>((i * 4095) / (AD_BL_LIN_LEN - 1));
    }
    for (int i = 0; i < AD_BL_ATT_LUT_LEN; i++) {
        blAtt[i] = 4095;
    }

    memset(&pp, 0, sizeof(pp));
    pp.op = mdp_op_ad_cfg;
    pp.data.ad_init_cfg.ops = MDP_PP_AD_INIT | MDP_PP_OPS_ENABLE;
    mdss_ad_init& init = pp.data.ad_init_cfg.params.init;
    for (int i = 0; i < kAdLutEntries; i++) {
        init.asym_lut[i] = static_cast<uint32_t>(asym[i]) & 0xffff;
        init.color_corr_lut[i] = static_cast<uint32_t>(cc[i]) & 0x0fff;
    }
    init.i_control[0] = static_cast<uint8_t>(ip[0]);
    init.i_control[1] = static_cast<uint8_t>(ip[1]);
    init.black_lvl = static_cast<uint16_t>(ip[2]);
    init.white_lvl = static_cast<uint16_t>(ip[3]);
    init.var = static_cast<uint8_t>(ip[4]);
    init.limit_ampl = static_cast<uint8_t>(ip[5]);
    init.i_dither = static_cast<uint8_t>(ip[6]);
    init.slope_max = static_cast<uint8_t>(ip[7]);
    init.slope_min = static_cast<uint8_t>(ip[8]);
    init.dither_ctl = static_cast<uint8_t>(ip[9]);
    init.format = static_cast<uint8_t>(ip[10]);
    init.auto_size = static_cast<uint8_t>(ip[11]);
    init.frame_w = static_cast<uint16_t>(ip[12]);
    init.frame_h = static_cast<uint16_t>(ip[13]);
    init.bl_lin_len = AD_BL_LIN_LEN;
    init.bl_att_len = AD_BL_ATT_LUT_LEN;
    init.bl_lin = blLin;
    init.bl_lin_inv = blLin;
    init.bl_att_lut = blAtt;
    int rc = send(&pp, "AD init");
    if (rc != 0) return rc;

    memset(&pp, 0, sizeof(pp));
    pp.op = mdp_op_ad_cfg;
    pp.data.ad_init_cfg.ops = MDP_PP_AD_CFG | MDP_PP_OPS_ENABLE;
    mdss_ad_cfg& cfg = pp.data.ad_init_cfg.params.cfg;
    cfg.mode = MDSS_AD_MODE_AUTO_STR;
    for (int i = 0; i < kAdLutEntries; i++) {
        cfg.al_calib_lut[i] = static_cast<uint32_t>(al[i]) & 0xffff;
    }
    cfg.backlight_min = static_cast<uint16_t>(cp[0]);
    cfg.backlight_max = static_cast<uint16_t>(cp[1]);
    cfg.backlight_scale = static_cast<uint16_t>(cp[2]);
    cfg.amb_light_min = static_cast<uint16_t>(cp[3]);
    cfg.filter[0] = static_cast<uint16_t>(cp[4]);
    cfg.filter[1] = static_cast<uint16_t>(cp[5]);
    cfg.calib[0] = static_cast<uint16_t>(cp[6]);
    cfg.calib[1] = static_cast<uint16_t>(cp[7]);
    cfg.calib[2] = static_cast<uint16_t>(cp[8]);
    cfg.calib[3] = static_cast<uint16_t>(cp[9]);
    cfg.strength_limit = static_cast<uint8_t>(cp[10] & 0xff);
    cfg.t_filter_recursion = static_cast<uint8_t>((cp[10] >> 8) & 0xff);
    cfg.stab_itr = static_cast<uint16_t>((cp[10] >> 16) & 0xffff);
    cfg.bl_ctrl_mode = MDSS_AD_BL_CTRL_MODE_DIS;
    rc = send(&pp, "AD cfg");
    if (rc != 0) {
        // Roll back half-configured AD init on failure.
        memset(&pp, 0, sizeof(pp));
        pp.op = mdp_op_ad_cfg;
        pp.data.ad_init_cfg.ops = MDP_PP_OPS_DISABLE;
        send(&pp, "AD rollback");
    }
    return rc;
}

jint setAdInput(JNIEnv*, jclass, jint ambLight) {
    msmfb_mdp_pp pp;
    memset(&pp, 0, sizeof(pp));
    pp.op = mdp_op_ad_input;
    pp.data.ad_input.mode = MDSS_AD_MODE_AUTO_STR;
    int clamped = ambLight < 0 ? 0 : (ambLight > 65535 ? 65535 : ambLight);
    pp.data.ad_input.in.amb_light = static_cast<uint32_t>(clamped);
    return send(&pp, "AD input");
}

const JNINativeMethod kMethods[] = {
        {"nativeSetPcc", "([J)I", reinterpret_cast<void*>(setPcc)},
        {"nativeSetLuts", "([I[I)I", reinterpret_cast<void*>(setLuts)},
        {"nativeSetPa", "(ZIIII)I", reinterpret_cast<void*>(setPa)},
        {"nativeSetAdConfig", "(Z[I[I[I[I[I)I", reinterpret_cast<void*>(setAdConfig)},
        {"nativeSetAdInput", "(I)I", reinterpret_cast<void*>(setAdInput)},
};

}  // namespace

extern "C" jint JNI_OnLoad(JavaVM* vm, void*) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    jclass cls = env->FindClass("com/android/server/display/color/LumiaColourPipeline");
    if (cls == nullptr ||
        env->RegisterNatives(cls, kMethods, sizeof(kMethods) / sizeof(kMethods[0])) != JNI_OK) {
        return JNI_ERR;
    }
    return JNI_VERSION_1_6;
}
