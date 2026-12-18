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
#include "windows_ltm_hw.h"
#include "windows_srgb_offsets.h"
#include "../windows_color/windows_vibrance_snapshot.h"
#include "../windows_color/windows_srgb_snapshot.h"

#define RE16_IOCTL_MAX_ORIG_NODES 96u
#define RE16_IOCTL_MAX_EXTRA_NODES 16u
#define RE16_IOCTL_MAX_TOTAL_NODES (RE16_IOCTL_MAX_ORIG_NODES + RE16_IOCTL_MAX_EXTRA_NODES)
#define RE16_VIBRANCE_MAX_AGE_US 500000u
#define RE16_SRGB_MAX_AGE_US     5000000u
#define RE16_LA40_MAX_AGE_US     5000000u

static inline int re16_ioctl_prop_on(const char *key)
{
    char v[PROP_VALUE_MAX] = {0};
    return __system_property_get(key, v) == 1 && v[0] == '1';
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

static int re16_query_la40(uint64_t now_us, struct talkman_re16_la40_lut *out)
{
    /* Priority 1: optional MICOPT ContrastLUTY export in libtalkman_windows_af.so */
    void *aec = dlopen("/vendor/lib/libtalkman_windows_af.so",
                       RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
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

    /* LTM44 HW register fixes (LUKA 17) */
    uint32_t ltm_words[TALKMAN_VFE44_LTM_BLOCK_WORDS];
    int ltm_patched;
    int ltm_is_split;
    struct windows_ltm_hw_diff ltm_diff;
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
        if (re16_query_la40(now_us, &lut)) {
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
                    "RE16_LA40_NOSOURCE n=%u (no fresh MICOPT LUT from libtalkman_windows_af.so and no tone fallback)", n);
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
};

static int re16_prepare_single_modcfg(const void *argument, uint32_t enable_bits,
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
                "tone=%d bank=%u fixedCmdLen=%u dmi0=%08x dmi31=%08x dmi63=%08x",
                fd, p->la_snap.profile, p->la_snap.session, p->la_snap.frame,
                p->la_snap.source == 1u ? "micopt" : "tone", p->la_snap.tone_index,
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
