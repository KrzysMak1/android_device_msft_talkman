#ifndef TALKMAN_ISP_RE16_IOCTL_H
#define TALKMAN_ISP_RE16_IOCTL_H

#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include "isp_ioctl_capture.h"
#include "windows_vibrance_sce40.h"
#include "windows_la40_pack.h"
#include "windows_la40_frame.h"
#include "windows_ltm_hw.h"
#include "windows_srgb_offsets.h"
#include "../windows_color/windows_vibrance_snapshot.h"
#include "../windows_color/windows_srgb_snapshot.h"

#define TALKMAN_BPC44_PROP "persist.vendor.camera.talkman.re16.bpc44"
#define TALKMAN_ABFOFF_PROP "persist.vendor.camera.talkman.re16.abfoff"
#define TALKMAN_CHROMAOFF_PROP "persist.vendor.camera.talkman.re16.chromaoff"
#define TALKMAN_LTMWIN_PROP "persist.vendor.camera.talkman.re16.ltmwin"

/* VFE44 module-enable bits verified in libmmcamera2_isp_modules.so (0x17056..0x1726e):
 *   0x440 bit 3  (0x00000008): ABF44  (ID 5; bit 0=BPC44, bit 1=BCC44)
 *   0x668 bit 24 (0x01000000): CS40   (ID 24)
 *   0x668 bit 28 (0x10000000): MCE40  (ID 25)
 *   0x018 bit 20 (0x00100000): SCE40  (ID 26) */
#define TALKMAN_VFE44_REG_DEMOSAIC_CFG 0x440u
#define TALKMAN_VFE44_DEMOSAIC_ABF_BIT (1u << 3)
#define TALKMAN_VFE44_REG_CHROMA_CFG   0x668u
#define TALKMAN_VFE44_CHROMA_CS_BIT    (1u << 24)
#define TALKMAN_VFE44_CHROMA_MCE_BIT   (1u << 28)
#define TALKMAN_VFE44_CHROMA_CSMCE_BITS (TALKMAN_VFE44_CHROMA_CS_BIT | TALKMAN_VFE44_CHROMA_MCE_BIT)
#define RE16_IOCTL_MAX_ORIG_NODES 96u
#define RE16_IOCTL_MAX_EXTRA_NODES 20u
#define RE16_IOCTL_MAX_TOTAL_NODES (RE16_IOCTL_MAX_ORIG_NODES + RE16_IOCTL_MAX_EXTRA_NODES)
#define RE16_VIBRANCE_MAX_AGE_US 500000u
#define RE16_SRGB_MAX_AGE_US     5000000u
#define RE16_LA40_MAX_AGE_US     5000000u

static inline int re16_ioctl_prop_on(const char *key)
{
    char v[PROP_VALUE_MAX] = {0};
    return __system_property_get(key, v) == 1 && v[0] == '1';
}

static inline int re16_ioctl_bpc_mode(void)
{
    char v[PROP_VALUE_MAX] = {0};
    if (__system_property_get(TALKMAN_BPC44_PROP, v) != 1)
        return 0;
    if (v[0] == '1') return 1;
    if (v[0] == '2') return 2;
    return 0;
}

typedef int (*re16_vibrance_get_fn)(struct talkman_re16_vibrance_snapshot *);
typedef int (*re16_srgb_get_fn)(struct talkman_re16_srgb_snapshot *);
typedef int (*re16_aec_la40_fn)(struct talkman_re16_la40_lut *);
int talkman_re16_gamma_la40_snapshot_v1(struct talkman_re16_la40_lut *out);
int talkman_re16_ltm_is_split_v1(void);

static int re16_query_vibrance(uint64_t now_us, struct talkman_re16_vibrance_snapshot *out)
{
    void *lib = dlopen("/vendor/lib/libtalkman_windows_color.so",
                       RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
    if (!lib)
        return 0;
    re16_vibrance_get_fn fn = (re16_vibrance_get_fn)dlsym(lib, "talkman_re16_vibrance_snapshot_v1");
    int ok = 0;
    if (fn && !fn(out) && out->version == TALKMAN_RE16_VIBRANCE_VERSION &&
        out->mono_us && now_us >= out->mono_us &&
        now_us - out->mono_us <= RE16_VIBRANCE_MAX_AGE_US)
        ok = 1;
    dlclose(lib);
    return ok;
}

static int re16_query_srgb(uint64_t now_us, struct talkman_re16_srgb_snapshot *out)
{
    void *lib = dlopen("/vendor/lib/libtalkman_windows_color.so",
                       RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
    if (!lib)
        return 0;
    re16_srgb_get_fn fn = (re16_srgb_get_fn)dlsym(lib, "talkman_re16_srgb_snapshot_v1");
    int ok = 0;
    if (fn && !fn(out) && out->version == TALKMAN_RE16_SRGB_VERSION &&
        out->mono_us && now_us >= out->mono_us &&
        now_us - out->mono_us <= RE16_SRGB_MAX_AGE_US)
        ok = 1;
    dlclose(lib);
    return ok;
}

/* Tracks whether RE16 previously enabled VFE44 SCE40 bit 20 or LA40 bit 16
 * so toggling either prop back to 0 cleanly clears its bit on the next list ioctl. */
static unsigned re16_sce40_active;
static unsigned re16_sce40_logs;
static unsigned re16_srgb_logs;
/* WB-only lists can reuse offsets from the same active ISP stream. */
static pthread_mutex_t re16_native_cc_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int valid, fd;
    uint32_t sensor, session;
    uint32_t offsets[TALKMAN_CC40_OFF_COUNT];
} re16_native_cc;
static unsigned re16_srgb_skip_logs;
static unsigned re16_la40_active;
static unsigned re16_la40_bank;
static unsigned re16_la40_logs;
static unsigned re16_la40_nosrc;
static unsigned re16_ltmhw_logs;

static int re16_query_la40(int fd, uint64_t now_us, uint32_t *sof, struct talkman_re16_la40_lut *out)
{
    /* Priority 1: optional MICOPT ContrastLUTY export in libtalkman_windows_af.so */
    void *aec = dlopen("/vendor/lib/libtalkman_windows_af.so",
                       RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
    if (re16_frame_la_on()) {
        /* No file, tone or nearest-frame substitution on a miss. */
        if (!aec) return 0;
        struct re16_pix_stamp pix={0};
        int (*get)(uint32_t,uint64_t,struct talkman_re16_la40_lut *)=
            dlsym(aec,"talkman_windows_aec_contrast_lut_v2");
        int seen=re16_pix_stamp(fd,0,now_us,&pix);
        *sof=pix.sof;
        int ok=seen && get && !get(pix.sof,pix.us,out) &&
            out->version==TALKMAN_RE16_LA40_LUT_VERSION && out->source==3 &&
            out->session && out->frame && out->profile<=1 && (int32_t)(pix.sof-out->frame)>=0 &&
            out->mono_us && now_us>=out->mono_us && now_us-out->mono_us<=250000u;
        dlclose(aec);
        return ok;
    }
    if (aec) {
        re16_aec_la40_fn fn = (re16_aec_la40_fn)dlsym(aec, "talkman_windows_aec_contrast_lut_v1");
        int ok = 0;
        if (fn && !fn(out) && out->version == TALKMAN_RE16_LA40_LUT_VERSION &&
            out->mono_us && now_us >= out->mono_us &&
            now_us - out->mono_us <= RE16_LA40_MAX_AGE_US)
            ok = 1;
        dlclose(aec);
        if (ok)
            return 1;
    }
    /* Priority 2: live tone-curve ContrastLUTY from windows_gamma_bridge.c */
    if (!talkman_re16_gamma_la40_snapshot_v1(out) &&
        out->version == TALKMAN_RE16_LA40_LUT_VERSION &&
        out->mono_us && now_us >= out->mono_us &&
        now_us - out->mono_us <= RE16_LA40_MAX_AGE_US)
        return 1;
    return 0;
}

struct re16_ioctl_plan {
    struct vfe_list32 nodes[RE16_IOCTL_MAX_TOTAL_NODES];
    uint32_t orig_addrs[RE16_IOCTL_MAX_ORIG_NODES];
    unsigned count;
    int modified;
    int fd;

    struct vfe_reg32 bpc_enable;
    uint32_t bpc_words[4], bcc_words[4], bpc_session;
    uint32_t bpc_dyn_mask;

    /* Vibrance / SCE40 appended payload (LUKA 14) */
    struct vfe_reg32 sce_reg;
    uint32_t sce_words[TALKMAN_VFE44_SCE40_WORDS];
    struct vfe_reg32 modcfg_reg;
    int sce_appended;
    int sce_disabled;
    struct talkman_re16_vibrance_snapshot vib_snap;
    struct talkman_re16_sce40_scales vib_scales;

    /* Atomic WB40 + CC40 sRGB payload (LUKA 13) */
    struct vfe_reg32 wb40_reg;
    uint32_t wb40_words[TALKMAN_VFE44_WB40_WORDS];
    struct vfe_reg32 cc40_reg;
    uint32_t cc40_words[TALKMAN_VFE44_CC40_WORDS];
    int srgb_applied;
    int srgb_wb_appended;
    int srgb_cc_appended;
    struct talkman_re16_srgb_snapshot srgb_snap;

    /* Live Contrast / LA40 payload + cmd_len=4->8 fix (LUKA 19) */
    uint32_t la_fix_data[4][2];
    unsigned la_cmdlen_fixed;
    struct vfe_reg32 la_dmi_cmds[5];
    uint32_t la_dmi_buf[3 + 64]; /* [select, addr=0, deselect=0x100, 64 packed words] */
    struct vfe_reg32 la_bank_reg;
    uint32_t la_bank_word;
    struct vfe_reg32 la_modcfg_reg;
    int la_appended;
    int la_disabled;
    struct talkman_re16_la40_lut la_snap;
    uint32_t la_sof;

    /* LTM44 HW register fixes (LUKA 17) */
    uint32_t ltm_words[TALKMAN_VFE44_LTM_BLOCK_WORDS];
    int ltm_patched;
    int ltm_is_split;
    struct windows_ltm_hw_diff ltm_diff;

    /* N1 tuning disable masks (ABF44 0x440 bit 3; CS40/MCE40 0x668; SCE40 0x018 bit 20) */
    struct vfe_reg32 n1_abf_reg;
    struct vfe_reg32 n1_csmce_reg;
    struct vfe_reg32 n1_sce_reg;
    int n1_abf_cleared;
    int n1_csmce_cleared;
    int n1_sce_cleared;
    int n1_vib_active;
};

static int re16_copy_list(const void *head, struct re16_ioctl_plan *p)
{
    if (!head || !p)
        return 1;
    uintptr_t cur = (uintptr_t)head;
    p->count = 0;
    for (unsigned i = 0; i < RE16_IOCTL_MAX_ORIG_NODES; ++i) {
        for (unsigned j = 0; j < i; ++j)
            if (p->orig_addrs[j] == (uint32_t)cur)
                return 1;
        p->orig_addrs[i] = (uint32_t)cur;
        if (vfe_copy_memory(&p->nodes[i], (const void *)cur, sizeof(struct vfe_list32)))
            return 1;
        p->count = i + 1u;
        if (!p->nodes[i].next)
            break;
        if (p->nodes[i].next_size != sizeof(struct vfe_list32))
            return 1;
        cur = (uintptr_t)p->nodes[i].next;
    }
    if (!p->count || p->nodes[p->count - 1u].next != 0)
        return 1;
    for (unsigned i = 0; i < p->count; ++i) {
        p->nodes[i].next = (i + 1u < p->count) ? (uint32_t)(uintptr_t)&p->nodes[i + 1u] : 0u;
        p->nodes[i].next_size = (i + 1u < p->count) ? (uint32_t)sizeof(struct vfe_list32) : 0u;
    }
    return 0;
}

static int re16_append_node(struct re16_ioctl_plan *p, struct vfe_cfg32 cfg)
{
    if (p->count >= RE16_IOCTL_MAX_TOTAL_NODES)
        return 1;
    unsigned idx = p->count++;
    p->nodes[idx] = (struct vfe_list32){ .cfg = cfg, .next = 0u, .next_size = 0u };
    if (idx > 0) {
        p->nodes[idx - 1u].next = (uint32_t)(uintptr_t)&p->nodes[idx];
        p->nodes[idx - 1u].next_size = (uint32_t)sizeof(struct vfe_list32);
    }
    p->modified = 1;
    return 0;
}

/* The P3 rear wrappers supply the SMIApp trigger and both endpoints.
 * Retain the native per-frame interpolation. Only pair a complete Windows
 * packet with Clark pipeline44's module 3 mask (0x1709a -> 0x1724e).
 * Never force BPC on a stream without a matching hardware update. */
static void re16_prepare_bpc44(struct re16_ioctl_plan *p, uint32_t session)
{
    static const struct vfe_reg32 packet = {0x444, 0, 16, 0};
    struct vfe_cfg32 *match = NULL;
    if (!session || p->count >= RE16_IOCTL_MAX_TOTAL_NODES)
        return;
    for (unsigned i = 0; i < p->count; ++i) {
        struct vfe_cfg32 *cfg = &p->nodes[i].cfg;
        struct vfe_reg32 reg;
        if (cfg->num_cfg != 1 || cfg->cmd_len != 16 || !cfg->commands ||
            (cfg->commands & 3u) ||
            vfe_copy_memory(&reg, (void *)(uintptr_t)cfg->commands, sizeof reg) ||
            memcmp(&reg, &packet, sizeof reg))
            continue;
        if (match || !cfg->data || (cfg->data & 3u))
            return;
        match = cfg;
    }
    uint32_t *w = p->bpc_words;
    if (!match || vfe_copy_memory(w, (void *)(uintptr_t)match->data, sizeof p->bpc_words) ||
        (w[0] & 255u) != 32 || (w[0] >> 8) < 64 || (w[0] >> 8) > 96 ||
        w[1] != 0x00205002 || w[2] != 0x01405002 || w[3] != 0x00005002)
        return;
    p->bpc_enable = (struct vfe_reg32){0x440, 1, 1, 3};
    if (!re16_append_node(p, (struct vfe_cfg32){
            .num_cfg = 1, .commands = (uint32_t)(uintptr_t)&p->bpc_enable })) {
        match->data = (uint32_t)(uintptr_t)w;
        p->bpc_session = session;
    }
}

/* N1 Task 6 (re16.bpc44=2): pair validated dynamic AutoTuner BPC44 (0x444,
 * offsets=[20]*8 -> 0x01405014/0x01405014/0x00005014) and BCC44 (0x454,
 * offsets=[80]*8 -> 0x05014050/0x05014050/0x00014050) with VFE44 0x440
 * bits 0|1 on both cameras. Never touches bit 3 (ABF44). */
static inline int re16_bpc_dyn_fmin_fmax_ok(uint32_t w0)
{
    uint32_t fmin = w0 & 255u;
    uint32_t fmax = (w0 >> 8) & 255u;
    return (w0 >> 16) == 0u && fmin >= 50u && fmin <= 62u &&
           fmax >= 65u && fmax <= 77u && fmin <= fmax;
}

static void re16_prepare_bpc44_dyn(struct re16_ioctl_plan *p, uint32_t session)
{
    static const struct vfe_reg32 bpc_pkt = {0x444, 0, 16, 0};
    static const struct vfe_reg32 bcc_pkt = {0x454, 0, 16, 0};
    struct vfe_cfg32 *bpc_match = NULL, *bcc_match = NULL;
    if (!session || p->count >= RE16_IOCTL_MAX_TOTAL_NODES)
        return;
    for (unsigned i = 0; i < p->count; ++i) {
        struct vfe_cfg32 *cfg = &p->nodes[i].cfg;
        struct vfe_reg32 reg;
        if (cfg->num_cfg != 1 || cfg->cmd_len != 16 || !cfg->commands ||
            (cfg->commands & 3u) ||
            vfe_copy_memory(&reg, (void *)(uintptr_t)cfg->commands, sizeof reg))
            continue;
        if (!memcmp(&reg, &bpc_pkt, sizeof reg)) {
            if (bpc_match || !cfg->data || (cfg->data & 3u))
                return;
            bpc_match = cfg;
        } else if (!memcmp(&reg, &bcc_pkt, sizeof reg)) {
            if (bcc_match || !cfg->data || (cfg->data & 3u))
                return;
            bcc_match = cfg;
        }
    }
    uint32_t mask = 0u;
    if (bpc_match &&
        !vfe_copy_memory(p->bpc_words, (void *)(uintptr_t)bpc_match->data, sizeof p->bpc_words) &&
        re16_bpc_dyn_fmin_fmax_ok(p->bpc_words[0]) &&
        p->bpc_words[1] == 0x01405014u &&
        p->bpc_words[2] == 0x01405014u &&
        p->bpc_words[3] == 0x00005014u) {
        mask |= 1u;
    } else {
        bpc_match = NULL;
    }
    if (bcc_match &&
        !vfe_copy_memory(p->bcc_words, (void *)(uintptr_t)bcc_match->data, sizeof p->bcc_words) &&
        re16_bpc_dyn_fmin_fmax_ok(p->bcc_words[0]) &&
        p->bcc_words[1] == 0x05014050u &&
        p->bcc_words[2] == 0x05014050u &&
        p->bcc_words[3] == 0x00014050u) {
        mask |= 2u;
    } else {
        bcc_match = NULL;
    }
    if (!mask)
        return;
    p->bpc_enable = (struct vfe_reg32){0x440, mask, mask, 3};
    if (!re16_append_node(p, (struct vfe_cfg32){
            .num_cfg = 1, .commands = (uint32_t)(uintptr_t)&p->bpc_enable })) {
        if (bpc_match) bpc_match->data = (uint32_t)(uintptr_t)p->bpc_words;
        if (bcc_match) bcc_match->data = (uint32_t)(uintptr_t)p->bcc_words;
        p->bpc_session = session;
        p->bpc_dyn_mask = mask;
    }
}

/* Scan list for colour-pipeline presence (WB40 0x58c, CC40 0x5d0, CE40 0x640)
 * and apply RE16 VFE44 patches into the temporary plan (never mutating caller memory). */
static void re16_prepare_list_patches(struct re16_ioctl_plan *p, uint64_t now_us,
                                      int vib_on, int srgb_on, int la40_on, int ltmhw_on)
{
    int has_color_pipe = 0;
    int wb_node = -1, cc_node = -1;
    uint32_t cc_data_offset = 0;
    for (unsigned i = 0; i < p->count; ++i) {
        struct vfe_cfg32 *c = &p->nodes[i].cfg;
        if (ltmhw_on && !p->ltm_patched &&
            c->num_cfg == TALKMAN_VFE44_LTM_BLOCK_CMDS &&
            c->cmd_len == TALKMAN_VFE44_LTM_BLOCK_BYTES &&
            c->commands && !(c->commands & 3u) && c->data && !(c->data & 3u)) {
            struct vfe_reg32 r7[TALKMAN_VFE44_LTM_BLOCK_CMDS];
            if (!vfe_copy_memory(r7, (const void *)(uintptr_t)c->commands, sizeof(r7)) &&
                r7[0].offset == 0x978u && r7[0].type == 0u &&
                r7[1].offset == 0x980u && r7[1].data_offset == 0x08u && r7[1].length == 0x0cu &&
                r7[2].offset == 0x98cu && r7[2].data_offset == 0x14u && r7[2].length == 0x0cu &&
                r7[3].offset == 0x998u && r7[3].data_offset == 0x20u && r7[3].length == 0x18u &&
                r7[4].offset == 0x9b0u && r7[4].data_offset == 0x38u && r7[4].length == 0x08u &&
                r7[5].offset == 0xab0u && r7[5].data_offset == 0x40u && r7[5].length == 0x04u &&
                r7[6].offset == 0xab4u && r7[6].data_offset == 0x44u && r7[6].length == 0x04u &&
                !vfe_copy_memory(p->ltm_words, (const void *)(uintptr_t)c->data,
                                 sizeof(p->ltm_words))) {
                int split = talkman_re16_ltm_is_split_v1();
                if (windows_ltm_hw_patch_block(p->ltm_words, split, &p->ltm_diff)) {
                    c->data = (uint32_t)(uintptr_t)p->ltm_words;
                    p->ltm_patched = 1;
                    p->ltm_is_split = split;
                    p->modified = 1;
                }
            }
        }
        if (la40_on && c->num_cfg == 2u && c->cmd_len == 4u &&
            c->commands && !(c->commands & 3u) && c->data && !(c->data & 3u) &&
            p->la_cmdlen_fixed < 4u) {
            /* Fix Clark la40_reset_dmi_cfg cmd_len=4 bug (msm_isp_util.c rejects
             * cmd[1] offset 4 with -EINVAL when cmd_len < 8). */
            struct vfe_reg32 r2[2];
            uint32_t w0 = 0;
            if (!vfe_copy_memory(r2, (const void *)(uintptr_t)c->commands, sizeof(r2)) &&
                r2[0].offset == 0x910u && r2[0].data_offset == 0u && r2[0].length == 4u && r2[0].type == 1u &&
                r2[1].offset == 0x914u && r2[1].data_offset == 4u && r2[1].length == 4u && r2[1].type == 1u &&
                !vfe_copy_memory(&w0, (const void *)(uintptr_t)c->data, sizeof(w0))) {
                unsigned slot = p->la_cmdlen_fixed++;
                p->la_fix_data[slot][0] = w0;
                p->la_fix_data[slot][1] = 0u;
                c->cmd_len = 8u;
                c->data = (uint32_t)(uintptr_t)p->la_fix_data[slot];
                p->modified = 1;
            }
        }
        if (c->num_cfg == 1u && c->commands && !(c->commands & 3u)) {
            struct vfe_reg32 r;
            if (!vfe_copy_memory(&r, (const void *)(uintptr_t)c->commands, sizeof(r)) &&
                r.type == 0u) {
                if (r.offset == TALKMAN_VFE44_WB40_OFFSET && r.length == TALKMAN_VFE44_WB40_BYTES)
                    wb_node = (int)i;
                if (r.offset == TALKMAN_VFE44_CC40_OFFSET && r.length == TALKMAN_VFE44_CC40_BYTES) {
                    cc_node = (int)i;
                    cc_data_offset = r.data_offset;
                    has_color_pipe = 1;
                }
                if (r.offset == 0x640u && r.length == 0x24u)
                    has_color_pipe = 1;
            }
        }
    }

    /* LUKA 13: Atomic WB40 (0x58c) + CC40 (0x5d0) in the same REG_LIST_CFG ioctl. */
    if (srgb_on && (wb_node >= 0 || cc_node >= 0)) {
        struct talkman_re16_srgb_snapshot snap = {0};
        uint32_t native_cc[TALKMAN_CC40_WORDS] = {0};
        int native_valid = 0, offsets_ok = 0;
        if (cc_node >= 0) {
            const struct vfe_cfg32 *nc = &p->nodes[cc_node].cfg;
            const uint64_t data = (uint64_t)nc->data + cc_data_offset;
            if (nc->data && !(data & 3u) &&
                (uint64_t)cc_data_offset + sizeof(native_cc) <= nc->cmd_len &&
                data + sizeof(native_cc) <= 0x100000000ull &&
                !vfe_copy_memory(native_cc, (const void *)(uintptr_t)data, sizeof(native_cc)))
                native_valid = windows_srgb_native_block_plausible(native_cc);
        }
        if (re16_query_srgb(now_us, &snap)) {
            uint32_t *offsets = native_cc + TALKMAN_CC40_OFF_FIRST;
            const int nonzero = offsets[0] || offsets[1] || offsets[2];
            pthread_mutex_lock(&re16_native_cc_lock);
            const int same_stream = re16_native_cc.valid && re16_native_cc.fd == p->fd &&
                re16_native_cc.sensor == snap.sensor && re16_native_cc.session == snap.session;
            if (native_valid) {
                /* A zero triplet supplies no pedestal compensation. Leave the
                 * caller's WB/CC untouched and forget any older triplet. */
                re16_native_cc.valid = nonzero;
                re16_native_cc.fd = p->fd;
                re16_native_cc.sensor = snap.sensor;
                re16_native_cc.session = snap.session;
                memcpy(re16_native_cc.offsets, offsets, sizeof(re16_native_cc.offsets));
                offsets_ok = nonzero;
            } else if (same_stream) {
                memcpy(offsets, re16_native_cc.offsets, sizeof(re16_native_cc.offsets));
                offsets_ok = 1;
            } else {
                re16_native_cc.valid = 0;
            }
            pthread_mutex_unlock(&re16_native_cc_lock);

            if (!offsets_ok) {
                unsigned n = __atomic_fetch_add(&re16_srgb_skip_logs, 1u, __ATOMIC_RELAXED);
                if (n < 8u || n % 600u == 0u)
                    __android_log_print(4, "TalkmanISPSrgb",
                        "RE16_SRGB_OFFSETS_SKIP fd=%d sensor=%u session=%08x native=%s",
                        p->fd, snap.sensor, snap.session,
                        native_valid ? "zero" : cc_node >= 0 ? "invalid" : "missing");
            }
        }
        if (offsets_ok) {
            memcpy(p->wb40_words, snap.wb40_words, sizeof(p->wb40_words));
            memcpy(p->cc40_words, snap.cc40_words, sizeof(p->cc40_words));
            windows_srgb_keep_native_offsets(p->cc40_words, native_cc);
            p->wb40_reg = (struct vfe_reg32){
                .offset = TALKMAN_VFE44_WB40_OFFSET,
                .data_offset = 0u,
                .length = TALKMAN_VFE44_WB40_BYTES,
                .type = 0u,
            };
            p->cc40_reg = (struct vfe_reg32){
                .offset = TALKMAN_VFE44_CC40_OFFSET,
                .data_offset = 0u,
                .length = TALKMAN_VFE44_CC40_BYTES,
                .type = 0u,
            };
            int ok = 1;
            if (wb_node >= 0) {
                p->nodes[wb_node].cfg = (struct vfe_cfg32){
                    .num_cfg = 1u, .cmd_len = TALKMAN_VFE44_WB40_BYTES,
                    .data = (uint32_t)(uintptr_t)p->wb40_words,
                    .commands = (uint32_t)(uintptr_t)&p->wb40_reg,
                };
                p->modified = 1;
            } else if (!re16_append_node(p, (struct vfe_cfg32){
                    .num_cfg = 1u, .cmd_len = TALKMAN_VFE44_WB40_BYTES,
                    .data = (uint32_t)(uintptr_t)p->wb40_words,
                    .commands = (uint32_t)(uintptr_t)&p->wb40_reg,
                })) {
                p->srgb_wb_appended = 1;
            } else {
                ok = 0;
            }
            if (ok) {
                if (cc_node >= 0) {
                    p->nodes[cc_node].cfg = (struct vfe_cfg32){
                        .num_cfg = 1u, .cmd_len = TALKMAN_VFE44_CC40_BYTES,
                        .data = (uint32_t)(uintptr_t)p->cc40_words,
                        .commands = (uint32_t)(uintptr_t)&p->cc40_reg,
                    };
                    p->modified = 1;
                } else if (!re16_append_node(p, (struct vfe_cfg32){
                        .num_cfg = 1u, .cmd_len = TALKMAN_VFE44_CC40_BYTES,
                        .data = (uint32_t)(uintptr_t)p->cc40_words,
                        .commands = (uint32_t)(uintptr_t)&p->cc40_reg,
                    })) {
                    p->srgb_cc_appended = 1;
                } else {
                    ok = 0;
                }
            }
            if (ok) {
                p->srgb_applied = 1;
                p->srgb_snap = snap;
            }
        }
    }

    if (vib_on && has_color_pipe) {
        struct talkman_re16_vibrance_snapshot snap = {0};
        if (re16_query_vibrance(now_us, &snap)) {
            talkman_re16_build_sce40(snap.vib_strength, snap.skin_strength,
                                     snap.yboost_sat, p->sce_words, &p->vib_scales);
            p->sce_reg = (struct vfe_reg32){
                .offset = TALKMAN_VFE44_SCE40_OFFSET,
                .data_offset = 0u,
                .length = TALKMAN_VFE44_SCE40_BYTES,
                .type = 0u,
            };
            /* Masked write (type=3) to VFE_MODULE_CFG 0x018: data_offset=mask, length=value. */
            p->modcfg_reg = (struct vfe_reg32){
                .offset = 0x18u,
                .data_offset = TALKMAN_VFE44_MODCFG_SCE_BIT,
                .length = TALKMAN_VFE44_MODCFG_SCE_BIT,
                .type = 3u,
            };
            if (!re16_append_node(p, (struct vfe_cfg32){
                    .num_cfg = 1u, .cmd_len = TALKMAN_VFE44_SCE40_BYTES,
                    .data = (uint32_t)(uintptr_t)p->sce_words,
                    .commands = (uint32_t)(uintptr_t)&p->sce_reg,
                }) &&
                !re16_append_node(p, (struct vfe_cfg32){
                    .num_cfg = 1u, .cmd_len = 0u,
                    .data = 0u,
                    .commands = (uint32_t)(uintptr_t)&p->modcfg_reg,
                })) {
                p->sce_appended = 1;
                p->vib_snap = snap;
            }
        }
    } else if (!vib_on && __atomic_load_n(&re16_sce40_active, __ATOMIC_RELAXED) && has_color_pipe) {
        /* Prop was turned off mid-session: cleanly disable SCE40 bit 20. */
        p->modcfg_reg = (struct vfe_reg32){
            .offset = 0x18u,
            .data_offset = TALKMAN_VFE44_MODCFG_SCE_BIT,
            .length = 0u,
            .type = 3u,
        };
        if (!re16_append_node(p, (struct vfe_cfg32){
                .num_cfg = 1u, .cmd_len = 0u,
                .data = 0u,
                .commands = (uint32_t)(uintptr_t)&p->modcfg_reg,
            }))
            p->sce_disabled = 1;
    }

    /* LUKA 19: Live Contrast / LA40 (0x48f1b8 -> 0x524ccc -> 0x524f58 -> DMI 0x112/0x113 + 0x63c + 0x018 bit 16). */
    if (la40_on && has_color_pipe) {
        struct talkman_re16_la40_lut lut = {0};
        if (re16_query_la40(p->fd, now_us, &p->la_sof, &lut)) {
            uint32_t bank = __atomic_fetch_xor(&re16_la40_bank, 1u, __ATOMIC_RELAXED) & 1u;
            p->la_dmi_buf[0] = bank ? TALKMAN_VFE44_LA40_DMI_BANK1 : TALKMAN_VFE44_LA40_DMI_BANK0;
            p->la_dmi_buf[1] = 0u;
            p->la_dmi_buf[2] = 0x100u; /* deselect DMI */
            windows_la40_build_dmi(lut.lut_y, 1, p->la_dmi_buf + 3);
            p->la_dmi_cmds[0] = (struct vfe_reg32){ 0x910u, 0u,  4u,     1u };
            p->la_dmi_cmds[1] = (struct vfe_reg32){ 0x914u, 4u,  4u,     1u };
            p->la_dmi_cmds[2] = (struct vfe_reg32){ 0u,     12u, 0x100u, 5u };
            p->la_dmi_cmds[3] = (struct vfe_reg32){ 0x910u, 8u,  4u,     1u };
            p->la_dmi_cmds[4] = (struct vfe_reg32){ 0x914u, 4u,  4u,     1u };
            p->la_bank_word = bank;
            p->la_bank_reg = (struct vfe_reg32){ TALKMAN_VFE44_LA40_BANK_REG, 0u, 4u, 0u };
            p->la_modcfg_reg = (struct vfe_reg32){
                .offset = 0x18u,
                .data_offset = TALKMAN_VFE44_MODCFG_LA_BIT,
                .length = TALKMAN_VFE44_MODCFG_LA_BIT,
                .type = 3u,
            };
            if (!re16_append_node(p, (struct vfe_cfg32){
                    .num_cfg = 5u, .cmd_len = sizeof(p->la_dmi_buf),
                    .data = (uint32_t)(uintptr_t)p->la_dmi_buf,
                    .commands = (uint32_t)(uintptr_t)p->la_dmi_cmds,
                }) &&
                !re16_append_node(p, (struct vfe_cfg32){
                    .num_cfg = 1u, .cmd_len = 4u,
                    .data = (uint32_t)(uintptr_t)&p->la_bank_word,
                    .commands = (uint32_t)(uintptr_t)&p->la_bank_reg,
                }) &&
                !re16_append_node(p, (struct vfe_cfg32){
                    .num_cfg = 1u, .cmd_len = 0u,
                    .data = 0u,
                    .commands = (uint32_t)(uintptr_t)&p->la_modcfg_reg,
                })) {
                p->la_appended = 1;
                p->la_snap = lut;
            }
        } else {
            /* E5: R06 (la40=1) showed no RE16_LA40_* line at all; make a missing source visible. */
            unsigned n = __atomic_fetch_add(&re16_la40_nosrc, 1u, __ATOMIC_RELAXED);
            if (n < 3u || n % 600u == 0u)
                __android_log_print(4, "TalkmanISPContrast",
                    "RE16_LA40_NOSOURCE n=%u framed=%d sof=%u", n, re16_frame_la_on(), p->la_sof);
        }
    } else if (!la40_on && __atomic_load_n(&re16_la40_active, __ATOMIC_RELAXED) && has_color_pipe) {
        p->la_modcfg_reg = (struct vfe_reg32){
            .offset = 0x18u,
            .data_offset = TALKMAN_VFE44_MODCFG_LA_BIT,
            .length = 0u,
            .type = 3u,
        };
        if (!re16_append_node(p, (struct vfe_cfg32){
                .num_cfg = 1u, .cmd_len = 0u,
                .data = 0u,
                .commands = (uint32_t)(uintptr_t)&p->la_modcfg_reg,
            }))
            p->la_disabled = 1;
    }
}

/* On WINSRGB_SINGLE_REQUEST (0xc00c56c0) masked writes to 0x018, keep RE16 module
 * enable bits (SCE40 bit 20, LA40 bit 16) set when their props are active. */
struct re16_single_modcfg {
    struct vfe_cfg32 cfg;
    struct vfe_reg32 reg;
    struct vfe_reg32 regs[8];
};

/* N1: List-level VFE44 module-disable guard for:
 *   - re16.abfoff:    clear 0x440 bit 3 (ABF44; never touches BPC bit 0 / BCC bit 1)
 *   - re16.chromaoff: clear 0x668 bits 24|28 (ChromaSuppress40 + MCE40) and,
 *                     ONLY when !vib_on, clear 0x018 bit 20 (SCE40) so we never
 *                     collide with re16.vibrance or F7 E1. */
static void re16_prepare_n1_list(struct re16_ioctl_plan *p, int abfoff_on,
                                 int chromaoff_on, int vib_on)
{
    if (!abfoff_on && !chromaoff_on)
        return;

    int seen_color = 0, seen_440 = 0, seen_668 = 0, seen_018 = 0;
    for (unsigned i = 0; i < p->count; ++i) {
        const struct vfe_cfg32 *c = &p->nodes[i].cfg;
        if (c->num_cfg == 1u && c->commands && !(c->commands & 3u)) {
            struct vfe_reg32 r;
            if (!vfe_copy_memory(&r, (const void *)(uintptr_t)c->commands, sizeof(r))) {
                if (r.type == 0u && (r.offset == TALKMAN_VFE44_CC40_OFFSET || r.offset == 0x640u))
                    seen_color = 1;
                if (r.type == 3u) {
                    if (r.offset == TALKMAN_VFE44_REG_DEMOSAIC_CFG) seen_440 = 1;
                    else if (r.offset == TALKMAN_VFE44_REG_CHROMA_CFG) seen_668 = 1;
                    else if (r.offset == 0x18u) seen_018 = 1;
                }
            }
        }
    }
    if (abfoff_on && (seen_color || seen_440)) {
        p->n1_abf_reg = (struct vfe_reg32){
            .offset = TALKMAN_VFE44_REG_DEMOSAIC_CFG,
            .data_offset = TALKMAN_VFE44_DEMOSAIC_ABF_BIT,
            .length = 0u,
            .type = 3u,
        };
        if (!re16_append_node(p, (struct vfe_cfg32){
                .num_cfg = 1u, .cmd_len = 0u, .data = 0u,
                .commands = (uint32_t)(uintptr_t)&p->n1_abf_reg,
            }))
            p->n1_abf_cleared = 1;
    }
    if (chromaoff_on && (seen_color || seen_668)) {
        p->n1_csmce_reg = (struct vfe_reg32){
            .offset = TALKMAN_VFE44_REG_CHROMA_CFG,
            .data_offset = TALKMAN_VFE44_CHROMA_CSMCE_BITS,
            .length = 0u,
            .type = 3u,
        };
        if (!re16_append_node(p, (struct vfe_cfg32){
                .num_cfg = 1u, .cmd_len = 0u, .data = 0u,
                .commands = (uint32_t)(uintptr_t)&p->n1_csmce_reg,
            }))
            p->n1_csmce_cleared = 1;
    }
    if (chromaoff_on && !vib_on && !p->sce_appended && !p->sce_disabled &&
        (seen_color || seen_018)) {
        p->n1_sce_reg = (struct vfe_reg32){
            .offset = 0x18u,
            .data_offset = TALKMAN_VFE44_MODCFG_SCE_BIT,
            .length = 0u,
            .type = 3u,
        };
        if (!re16_append_node(p, (struct vfe_cfg32){
                .num_cfg = 1u, .cmd_len = 0u, .data = 0u,
                .commands = (uint32_t)(uintptr_t)&p->n1_sce_reg,
            }))
            p->n1_sce_cleared = 1;
    }
    p->n1_vib_active = vib_on ? 1 : 0;
}

/* N1 + existing single-request masked modcfg filter (supports num_cfg 1..8, matching
 * libmmcamera2_isp_modules.so 0x17208..0x17276 which batches 0x018/0x668/0x888/0x440). */
static int re16_prepare_single_modcfg_n1(const void *argument, uint32_t enable_018_bits,
                                         int abfoff_on, int chromaoff_on, int vib_on,
                                         struct re16_single_modcfg *out,
                                         int *abf_hit, int *csmce_hit, int *sce_hit)
{
    if (abf_hit) *abf_hit = 0;
    if (csmce_hit) *csmce_hit = 0;
    if (sce_hit) *sce_hit = 0;
    if (!argument || !out || (!enable_018_bits && !abfoff_on && !chromaoff_on))
        return 0;
    if (vfe_copy_memory(&out->cfg, argument, sizeof(out->cfg)))
        return 0;
    if (!out->cfg.num_cfg || out->cfg.num_cfg > 8u ||
        !out->cfg.commands || (out->cfg.commands & 3u))
        return 0;
    if (vfe_copy_memory(out->regs, (const void *)(uintptr_t)out->cfg.commands,
                        out->cfg.num_cfg * sizeof(struct vfe_reg32)))
        return 0;
    int changed = 0;
    for (unsigned i = 0; i < out->cfg.num_cfg; ++i) {
        struct vfe_reg32 *r = &out->regs[i];
        if (r->type != 3u)
            continue;
        if (r->offset == 0x18u) {
            if (enable_018_bits) {
                r->data_offset |= enable_018_bits;
                r->length |= enable_018_bits;
                changed = 1;
            }
            if (chromaoff_on && !vib_on) {
                r->data_offset |= TALKMAN_VFE44_MODCFG_SCE_BIT;
                r->length &= ~TALKMAN_VFE44_MODCFG_SCE_BIT;
                changed = 1;
                if (sce_hit) *sce_hit = 1;
            }
        } else if (abfoff_on && r->offset == TALKMAN_VFE44_REG_DEMOSAIC_CFG) {
            r->data_offset |= TALKMAN_VFE44_DEMOSAIC_ABF_BIT;
            r->length &= ~TALKMAN_VFE44_DEMOSAIC_ABF_BIT;
            changed = 1;
            if (abf_hit) *abf_hit = 1;
        } else if (chromaoff_on && r->offset == TALKMAN_VFE44_REG_CHROMA_CFG) {
            r->data_offset |= TALKMAN_VFE44_CHROMA_CSMCE_BITS;
            r->length &= ~TALKMAN_VFE44_CHROMA_CSMCE_BITS;
            changed = 1;
            if (csmce_hit) *csmce_hit = 1;
        }
    }
    if (!changed)
        return 0;
    out->cfg.commands = (uint32_t)(uintptr_t)out->regs;
    return 1;
}

static inline int re16_prepare_single_modcfg(const void *argument, uint32_t enable_bits,
                                             struct re16_single_modcfg *out)
{
    if (!argument || !out || !enable_bits)
        return 0;
    if (vfe_copy_memory(&out->cfg, argument, sizeof(out->cfg)))
        return 0;
    if (out->cfg.num_cfg != 1u || !out->cfg.commands || (out->cfg.commands & 3u))
        return 0;
    if (vfe_copy_memory(&out->reg, (const void *)(uintptr_t)out->cfg.commands, sizeof(out->reg)))
        return 0;
    if (out->reg.type != 3u || out->reg.offset != 0x18u)
        return 0;
    out->reg.data_offset |= enable_bits;
    out->reg.length |= enable_bits;
    out->cfg.commands = (uint32_t)(uintptr_t)&out->reg;
    return 1;
}

static void re16_post_list_log(int fd, int result, const struct re16_ioctl_plan *p)
{
    if (p->bpc_session) {
        static unsigned reports;
        unsigned n = __atomic_fetch_add(&reports, 1u, __ATOMIC_RELAXED);
        if (result < 0 || n < 24u || n % 120u == 0u) {
            if (p->bpc_dyn_mask)
                __android_log_print(4, "TalkmanISPBlack",
                    "RE16_BPC44_DYN_IOCTL fd=%d session=%08x mask440=%u bpc=%08x/%08x bcc=%08x/%08x rc=%d",
                    fd, p->bpc_session, p->bpc_dyn_mask,
                    p->bpc_words[0], p->bpc_words[1],
                    p->bcc_words[0], p->bcc_words[1], result);
            else
                __android_log_print(4, "TalkmanISPBlack",
                    "RE16_BPC44_IOCTL fd=%d session=%08x mask440=1 words=%08x/%08x/%08x/%08x rc=%d",
                    fd, p->bpc_session, p->bpc_words[0], p->bpc_words[1],
                    p->bpc_words[2], p->bpc_words[3], result);
        }
    }
    if (p->n1_abf_cleared) {
        static unsigned n1_abf_logs;
        unsigned n = __atomic_fetch_add(&n1_abf_logs, 1u, __ATOMIC_RELAXED);
        if (result < 0 || n < 16u || n % 240u == 0u)
            __android_log_print(4, "TalkmanISPTuning",
                "RE16_ABFOFF_IOCTL fd=%d reg=440 mask=8 val=0 rc=%d", fd, result);
    }
    if (p->n1_csmce_cleared || p->n1_sce_cleared) {
        static unsigned n1_chroma_logs;
        unsigned n = __atomic_fetch_add(&n1_chroma_logs, 1u, __ATOMIC_RELAXED);
        if (result < 0 || n < 16u || n % 240u == 0u)
            __android_log_print(4, "TalkmanISPTuning",
                "RE16_CHROMAOFF_IOCTL fd=%d cs_mce_off=%d sce_off=%d vib=%d rc=%d",
                fd, p->n1_csmce_cleared, p->n1_sce_cleared, p->n1_vib_active, result);
    }
    if (result < 0)
        return;
    if (p->srgb_applied) {
        unsigned n = __atomic_fetch_add(&re16_srgb_logs, 1u, __ATOMIC_RELAXED);
        if (n < 24u || n % 120u == 0u)
            __android_log_print(4, "TalkmanISPSrgb",
                "RE16_SRGB_IOCTL fd=%d sensor=%u session=%08x seq=%u mode=%s q=%u "
                "wbApp=%d ccApp=%d wb40=%08x/%08x cc=%03x/%03x/%03x/%03x/%03x/%03x/%03x/%03x/%03x off=%03x/%03x/%03x",
                fd, p->srgb_snap.sensor, p->srgb_snap.session, p->srgb_snap.sequence,
                p->srgb_snap.used_full ? "full" : "plain-safe", p->srgb_snap.q_code,
                p->srgb_wb_appended, p->srgb_cc_appended,
                p->wb40_words[0], p->wb40_words[1],
                p->cc40_words[0], p->cc40_words[1], p->cc40_words[2],
                p->cc40_words[3], p->cc40_words[4], p->cc40_words[5],
                p->cc40_words[6], p->cc40_words[7], p->cc40_words[8],
                p->cc40_words[9], p->cc40_words[10], p->cc40_words[11]);
    }
    if (p->sce_appended) {
        __atomic_store_n(&re16_sce40_active, 1u, __ATOMIC_RELAXED);
        unsigned n = __atomic_fetch_add(&re16_sce40_logs, 1u, __ATOMIC_RELAXED);
        if (n < 24u || n % 120u == 0u)
            __android_log_print(4, "TalkmanISPVibrance",
                "RE16_VIBRANCE_SCE40 fd=%d sensor=%u session=%08x totalQ8=%u "
                "outScale=%.4f edgeScale=%.4f coreScale=%.4f yboost=%.4f "
                "tri0=%06x/%06x ab0=%08x abOut=%08x fOut=%08x",
                fd, p->vib_snap.sensor, p->vib_snap.session, p->vib_snap.total_q8,
                p->vib_scales.outside, p->vib_scales.edge_skin,
                p->vib_scales.core_skin, p->vib_snap.yboost_sat,
                p->sce_words[0], p->sce_words[5],
                p->sce_words[10], p->sce_words[15], p->sce_words[33]);
    } else if (p->sce_disabled) {
        __atomic_store_n(&re16_sce40_active, 0u, __ATOMIC_RELAXED);
        __android_log_print(4, "TalkmanISPVibrance",
            "RE16_VIBRANCE_SCE40_DISABLED fd=%d", fd);
    }
    if (p->la_appended) {
        __atomic_store_n(&re16_la40_active, 1u, __ATOMIC_RELAXED);
        unsigned n = __atomic_fetch_add(&re16_la40_logs, 1u, __ATOMIC_RELAXED);
        if (n < 24u || n % 120u == 0u)
            __android_log_print(4, "TalkmanISPContrast",
                "RE16_LA40_ACTIVE fd=%d profile=%u session=%08x frame=%u src=%s "
                "sof=%u tone=%d bank=%u fixedCmdLen=%u dmi0=%08x dmi31=%08x dmi63=%08x",
                fd, p->la_snap.profile, p->la_snap.session, p->la_snap.frame,
                p->la_snap.source == 3u ? "micopt-frame" : p->la_snap.source == 1u ? "micopt" : "tone",
                p->la_sof, p->la_snap.tone_index,
                p->la_bank_word, p->la_cmdlen_fixed,
                p->la_dmi_buf[3], p->la_dmi_buf[3 + 31], p->la_dmi_buf[3 + 63]);
    } else if (p->la_disabled) {
        __atomic_store_n(&re16_la40_active, 0u, __ATOMIC_RELAXED);
        __android_log_print(4, "TalkmanISPContrast",
            "RE16_LA40_DISABLED fd=%d", fd);
    }
    if (p->ltm_patched) {
        unsigned n = __atomic_fetch_add(&re16_ltmhw_logs, 1u, __ATOMIC_RELAXED);
        if (n < 24u || n % 120u == 0u)
            __android_log_print(4, "TalkmanISPLtm",
                "RE16_LTM_HW_PATCH fd=%d split=%d mask=%02x %ux%u->%ux%u "
                "hCrop=%08x->%08x vCrop=%08x->%08x hMN=%08x->%08x vMN=%08x->%08x "
                "ipCW=%08x->%08x rgb2y=%08x/%08x",
                fd, p->ltm_is_split, p->ltm_diff.patched_mask,
                p->ltm_diff.h_in, p->ltm_diff.v_in, p->ltm_diff.h_out, p->ltm_diff.v_out,
                p->ltm_diff.old_h_crop, p->ltm_diff.new_h_crop,
                p->ltm_diff.old_v_crop, p->ltm_diff.new_v_crop,
                p->ltm_diff.old_h_mn, p->ltm_diff.new_h_mn,
                p->ltm_diff.old_v_mn, p->ltm_diff.new_v_mn,
                p->ltm_diff.old_ip_cw, p->ltm_diff.new_ip_cw,
                p->ltm_words[LTM_W_RGB2Y_0], p->ltm_words[LTM_W_RGB2Y_1]);
    }
}

#endif
