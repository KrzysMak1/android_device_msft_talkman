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
    row->rgb_0 = static_cast<uint32_t>(v[10]);
    row->rgb_1 = static_cast<uint32_t>(v[10] >> 32) & 0xff;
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

const JNINativeMethod kMethods[] = {
        {"nativeSetPcc", "([J)I", reinterpret_cast<void*>(setPcc)},
        {"nativeSetLuts", "([I[I)I", reinterpret_cast<void*>(setLuts)},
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
