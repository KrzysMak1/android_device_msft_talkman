#ifndef TALKMAN_WINDOWS_LTM_HW_H
#define TALKMAN_WINDOWS_LTM_HW_H

#include <stdint.h>
#include <stddef.h>

#define TALKMAN_RE16_LTMHW_PROP "persist.vendor.camera.talkman.re16.ltmhw"

/* Exact Windows VFE44 LTM44 RGB2Y BT.601 Q10 coefficients from qccamcore:0x005267f0
 * packed per qccamisp:0x00426e04..0x426e26:
 *   c1 = round(0.299 * 1024) = 306  (bits [9:0])
 *   c2 = round(0.587 * 1024) = 601  (bits [19:10])
 *   c3 = round(0.114 * 1024) = 117  (bits [29:20])
 *   -> 306 | (601 << 10) | (117 << 20) = 0x07596532u */
#define TALKMAN_VFE44_LTM_RGB2Y_0_WIN 0x07596532u
#define TALKMAN_VFE44_LTM_RGB2Y_1_MASK 0x03ff03ffu /* c4=0 on VFE44 (qccamisp:0x426e32..0x426e40) */

#define TALKMAN_VFE44_LTM_BLOCK_CMDS  7u
#define TALKMAN_VFE44_LTM_BLOCK_BYTES 0x48u
#define TALKMAN_VFE44_LTM_BLOCK_WORDS 18u

/* Word indices inside Clark's 7-command LTM44 register payload (0x48 bytes):
 *   cmd 0: 0x978 (len 0x04, off 0x00) -> w[0]
 *   (4-byte gap at off 0x04 -> w[1])
 *   cmd 1: 0x980 (len 0x0c, off 0x08) -> w[2]=0x980 H_SCALE_CFG, w[3]=0x984 H_SCALE_MN, w[4]=0x988
 *   cmd 2: 0x98c (len 0x0c, off 0x14) -> w[5]=0x98c V_SCALE_CFG, w[6]=0x990 V_SCALE_MN, w[7]=0x994
 *   cmd 3: 0x998 (len 0x18, off 0x20) -> w[8]=0x998..w[12]=0x9a8 IP_CW, w[13]=0x9ac IP_CH
 *   cmd 4: 0x9b0 (len 0x08, off 0x38) -> w[14]=0x9b0 RGB2Y_0, w[15]=0x9b4 RGB2Y_1
 *   cmd 5: 0xab0 (len 0x04, off 0x40) -> w[16]=0xab0 H_CROP
 *   cmd 6: 0xab4 (len 0x04, off 0x44) -> w[17]=0xab4 V_CROP */
enum {
    LTM_W_CFG        = 0,
    LTM_W_H_SCALE    = 2,
    LTM_W_H_SCALE_MN = 3,
    LTM_W_V_SCALE    = 5,
    LTM_W_V_SCALE_MN = 6,
    LTM_W_IP_INV_CW  = 10,
    LTM_W_IP_INV_CH  = 11,
    LTM_W_IP_CW      = 12,
    LTM_W_IP_CH      = 13,
    LTM_W_RGB2Y_0    = 14,
    LTM_W_RGB2Y_1    = 15,
    LTM_W_H_CROP     = 16,
    LTM_W_V_CROP     = 17,
};

struct windows_ltm_hw_diff {
    uint32_t patched_mask; /* bit 0=H_CROP, 1=V_CROP, 2=H_MN, 3=V_MN, 4=IP_CW, 5=RGB2Y */
    uint32_t h_in, h_out, v_in, v_out;
    uint32_t old_h_mn, new_h_mn;
    uint32_t old_v_mn, new_v_mn;
    uint32_t old_ip_cw, new_ip_cw;
    uint32_t old_h_crop, new_h_crop;
    uint32_t old_v_crop, new_v_crop;
};

/* Exact Windows qccamcore:0x005267f0 / 0x00519684 / qccamisp:0x00426c74 HW register
 * corrections applied to Clark's 18-word LTM44 payload. */
static inline int windows_ltm_hw_patch_block(uint32_t w[TALKMAN_VFE44_LTM_BLOCK_WORDS],
                                             int is_split,
                                             struct windows_ltm_hw_diff *diff)
{
    struct windows_ltm_hw_diff d = {0};

    uint32_t h_in  = w[LTM_W_H_SCALE] & 0x1fffu;
    uint32_t h_out = (w[LTM_W_H_SCALE] >> 16) & 0x1fffu;
    uint32_t v_in  = w[LTM_W_V_SCALE] & 0x3fffu;
    uint32_t v_out = (w[LTM_W_V_SCALE] >> 16) & 0x3fffu;
    d.h_in = h_in; d.h_out = h_out; d.v_in = v_in; d.v_out = v_out;

    /* 1) H_CROP (0xab0): Windows 0x519684 writes last_pixel = W - 1; Clark writes W. */
    d.old_h_crop = w[LTM_W_H_CROP];
    uint32_t h_last  = w[LTM_W_H_CROP] & 0x1fffu;
    uint32_t h_first = (w[LTM_W_H_CROP] >> 16) & 0x1fffu;
    if (h_in > 0u && h_first == 0u && h_last == h_in) {
        w[LTM_W_H_CROP] = (w[LTM_W_H_CROP] & ~0x1fffu) | ((h_in - 1u) & 0x1fffu);
        d.patched_mask |= 1u << 0;
    }
    d.new_h_crop = w[LTM_W_H_CROP];

    /* 2) V_CROP (0xab4): Windows 0x519684 writes last_line = H - 1; Clark writes H. */
    d.old_v_crop = w[LTM_W_V_CROP];
    uint32_t v_last  = w[LTM_W_V_CROP] & 0x3fffu;
    uint32_t v_first = (w[LTM_W_V_CROP] >> 16) & 0x3fffu;
    if (v_in > 0u && v_first == 0u && v_last == v_in) {
        w[LTM_W_V_CROP] = (w[LTM_W_V_CROP] & ~0x3fffu) | ((v_in - 1u) & 0x3fffu);
        d.patched_mask |= 1u << 1;
    }
    d.new_v_crop = w[LTM_W_V_CROP];

    /* 3) H_SCALE_MN (0x984): exact integer division ((1 << (reso + 13)) * h_in) / h_out. */
    d.old_h_mn = w[LTM_W_H_SCALE_MN];
    if (h_in > h_out && h_out > 0u) {
        uint32_t h_reso = (w[LTM_W_H_SCALE_MN] >> 20) & 3u;
        uint32_t phase = (uint32_t)(((uint64_t)h_in << (h_reso + 13u)) / (uint64_t)h_out);
        uint32_t new_w = (w[LTM_W_H_SCALE_MN] & ~0xfffffu) | (phase & 0xfffffu);
        if (new_w != w[LTM_W_H_SCALE_MN]) {
            w[LTM_W_H_SCALE_MN] = new_w;
            d.patched_mask |= 1u << 2;
        }
    }
    d.new_h_mn = w[LTM_W_H_SCALE_MN];

    /* 4) V_SCALE_MN (0x990): exact integer division ((1 << (reso + 13)) * v_in) / v_out. */
    d.old_v_mn = w[LTM_W_V_SCALE_MN];
    if (v_in > v_out && v_out > 0u) {
        uint32_t v_reso = (w[LTM_W_V_SCALE_MN] >> 20) & 3u;
        uint32_t phase = (uint32_t)(((uint64_t)v_in << (v_reso + 13u)) / (uint64_t)v_out);
        uint32_t new_w = (w[LTM_W_V_SCALE_MN] & ~0xfffffu) | (phase & 0xfffffu);
        if (new_w != w[LTM_W_V_SCALE_MN]) {
            w[LTM_W_V_SCALE_MN] = new_w;
            d.patched_mask |= 1u << 3;
        }
    }
    d.new_v_mn = w[LTM_W_V_SCALE_MN];

    /* 5) IP_CELLWIDTH (0x9a8): Windows 0x5267f0:65-92 sets [25:16] = cw_even when
     *    dual-VFE split is active (0 in non-split); Clark always leaves [25:16] = 0. */
    d.old_ip_cw = w[LTM_W_IP_CW];
    if (is_split) {
        uint32_t cw_even = w[LTM_W_IP_CW] & 0x3ffu;
        uint32_t cw_odd  = (w[LTM_W_IP_CW] >> 16) & 0x3ffu;
        if (cw_even > 0u && cw_odd == 0u) {
            w[LTM_W_IP_CW] = (w[LTM_W_IP_CW] & ~(0x3ffu << 16)) | (cw_even << 16);
            d.patched_mask |= 1u << 4;
        }
    }
    d.new_ip_cw = w[LTM_W_IP_CW];

    /* 6) RGB2Y (0x9b0 / 0x9b4): Windows BT.601 Q10 (c1=306, c2=601, c3=117) and c4=0 on VFE44. */
    uint32_t new_rgb0 = TALKMAN_VFE44_LTM_RGB2Y_0_WIN;
    uint32_t new_rgb1 = w[LTM_W_RGB2Y_1] & TALKMAN_VFE44_LTM_RGB2Y_1_MASK;
    if (w[LTM_W_RGB2Y_0] != new_rgb0 || w[LTM_W_RGB2Y_1] != new_rgb1) {
        w[LTM_W_RGB2Y_0] = new_rgb0;
        w[LTM_W_RGB2Y_1] = new_rgb1;
        d.patched_mask |= 1u << 5;
    }

    if (diff) *diff = d;
    return d.patched_mask != 0u;
}

/* Helper computing exact 0x5267f0 IP cell parameters directly from (W, H, is_split)
 * for Unicorn verification and diagnostics. */
static inline void windows_ltm_ip_cells_5267f0(uint32_t w, uint32_t h, int is_split,
                                               uint32_t *reg_9a0, uint32_t *reg_9a4,
                                               uint32_t *reg_9a8, uint32_t *reg_9ac)
{
    uint32_t cw = (w + 11u) / 12u; /* ceil(W / 12.0) */
    uint32_t ch = (h + 8u) / 9u;   /* ceil(H / 9.0) */
    uint32_t inv_cw = cw ? ((0x8000u / cw) & 0x7ffu) : 0u;
    uint32_t inv_ch = ch ? ((0x8000u / ch) & 0x7ffu) : 0u;
    uint32_t cw_odd = is_split ? cw : 0u;
    if (reg_9a0) *reg_9a0 = inv_cw | (inv_cw << 16);
    if (reg_9a4) *reg_9a4 = inv_ch | (inv_ch << 16);
    if (reg_9a8) *reg_9a8 = (cw & 0x3ffu) | ((cw_odd & 0x3ffu) << 16);
    if (reg_9ac) *reg_9ac = (ch & 0x3ffu) | ((ch & 0x3ffu) << 16);
}

#endif
