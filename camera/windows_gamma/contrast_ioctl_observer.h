#ifndef TALKMAN_CONTRAST_IOCTL_OBSERVER_H
#define TALKMAN_CONTRAST_IOCTL_OBSERVER_H

#include "isp_ioctl_capture.h"
#include "../windows_color/colour_registers.h"

struct contrast_observation {
    uint32_t count, node, bank, bytes, selector_bytes, fnv, first, middle, last;
    uint32_t colour_words[13]; /* Full WB40 or CC40 payload for diagnostics. */
};

/* Gamma44 uses one five-command list node per channel. Match the complete
 * descriptor because LTM44 and other blocks share the DMI port. */
static enum talkman_colour_write contrast_gamma_channel(const struct vfe_cfg32 *cfg,
        int (*copy)(void *, const void *, size_t), uint32_t *bank)
{
    static const struct vfe_reg32 gamma[] = {
        {0x910, 0, 4, 1}, {0x914, 4, 4, 1}, {0x10, 12, 0x400, 5},
        {0x910, 8, 4, 1}, {0x914, 4, 4, 1},
    };
    struct vfe_reg32 regs[5];
    uint32_t selector[3];
    if (cfg->cmd_len != 0x40c ||
        copy(regs, (const void *)(uintptr_t)cfg->commands, sizeof(regs)) ||
        memcmp(regs, gamma, sizeof(gamma)) ||
        copy(selector, (const void *)(uintptr_t)cfg->data, sizeof(selector)) ||
        selector[0] < 0x109 || selector[0] > 0x10e ||
        selector[1] != 0 || selector[2] != 0x100)
        return TALKMAN_COLOUR_WRITE_COUNT;

    uint32_t channel_bank = selector[0] - 0x109;
    *bank = channel_bank & 1;
    return TALKMAN_COLOUR_GAMMA_G + channel_bank / 2;
}

/* ChromaSuppress40 shares 0x668/0x66c with MCE. Only its three
 * commands together identify this packet. Preserve both masks in the hash. */
static int contrast_chroma_suppress(const struct vfe_cfg32 *cfg, uint32_t words[5],
        int (*copy)(void *, const void *, size_t))
{
    static const struct vfe_reg32 direct = {0x664, 0, 4, 0};
    struct vfe_reg32 regs[3];
    if (cfg->cmd_len != 4 ||
        copy(regs, (const void *)(uintptr_t)cfg->commands, sizeof(regs)) ||
        regs[0].offset != 0x668 || regs[1].offset != 0x66c ||
        regs[0].type != 3 || regs[1].type != 3 ||
        memcmp(regs + 2, &direct, sizeof(direct)) ||
        copy(words, (const void *)(uintptr_t)cfg->data, sizeof(words[0])))
        return 0;

    /* For type 3, data_offset and length in the write ABI are mask and value. */
    words[1] = regs[0].data_offset;
    words[2] = regs[0].length;
    words[3] = regs[1].data_offset;
    words[4] = regs[1].length;
    return 1;
}

/* LA40 queues four separate nodes: select DMI 0x112/0x113 and clear
 * the DMI address, write 64 words, deselect DMI, then select the LA bank
 * at 0x63c. Stock advertises 4 bytes in the select/deselect nodes
 * despite the second command's offset of 4. Read only the advertised
 * span and treat the group as submitted bytes, not a DMI readback. */
static void contrast_extract_writes(const void *head,
                                    struct contrast_observation out[TALKMAN_COLOUR_WRITE_COUNT],
                                    int (*copy)(void *, const void *, size_t))
{
    uintptr_t current = (uintptr_t)head;
    uint32_t la_bank = 0, selector_bytes = 0;
    for (unsigned index = 0; current && index < 100; ++index) {
        struct vfe_list32 node;
        if (copy(&node, (const void *)current, sizeof(node)))
            return;

        struct vfe_reg32 regs[2];
        uint32_t payload[256];
        enum talkman_colour_write kind = TALKMAN_COLOUR_WRITE_COUNT;
        uint32_t bank = 0, selector = 0, skip = 0;
        int readable = node.cfg.commands && node.cfg.data &&
                       !(node.cfg.commands & 3) && !(node.cfg.data & 3) &&
                       (uint64_t)node.cfg.data + node.cfg.cmd_len <= UINT64_C(0x100000000) &&
                       (uint64_t)node.cfg.commands + node.cfg.num_cfg * 16u <= UINT64_C(0x100000000);
        if (readable && node.cfg.num_cfg == 2 && (node.cfg.cmd_len == 4 || node.cfg.cmd_len == 8) &&
            !copy(regs, (const void *)(uintptr_t)node.cfg.commands, sizeof(regs)) &&
            !memcmp(regs, (const struct vfe_reg32[]){{0x910, 0, 4, 1}, {0x914, 4, 4, 1}},
                    sizeof(regs)) &&
            !copy(payload, (const void *)(uintptr_t)node.cfg.data, node.cfg.cmd_len)) {
            int zero_address = node.cfg.cmd_len == 4 || payload[1] == 0;
            la_bank = zero_address && (payload[0] == 0x112 || payload[0] == 0x113) ?
                      payload[0] : 0;
            selector_bytes = node.cfg.cmd_len;
        } else {
            if (readable && node.cfg.num_cfg == 3 &&
                contrast_chroma_suppress(&node.cfg, payload, copy)) {
                kind = TALKMAN_COLOUR_CS;
            } else if (readable && node.cfg.num_cfg == 5) {
                kind = contrast_gamma_channel(&node.cfg, copy, &bank);
                skip = 12;
            } else if (readable && node.cfg.num_cfg == 1 &&
                !copy(regs, (const void *)(uintptr_t)node.cfg.commands, sizeof(regs[0])) &&
                regs[0].data_offset == 0 && regs[0].length == node.cfg.cmd_len) {
                if (regs[0].type == 5 && regs[0].offset == 0 &&
                    node.cfg.cmd_len == 256 && la_bank) {
                    kind = TALKMAN_COLOUR_LA_DMI;
                    bank = la_bank & 1;
                    selector = selector_bytes;
                } else if (regs[0].type == 0) {
                    kind = talkman_colour_register(regs[0].offset, regs[0].length);
                    if (regs[0].offset == 0x63c && regs[0].length == 4)
                        kind = TALKMAN_COLOUR_LA_BANK;
                }
            }
            la_bank = 0;
            uint32_t bytes_count = kind < TALKMAN_COLOUR_WRITE_COUNT ?
                                   node.cfg.cmd_len - skip : 0;
            if (kind == TALKMAN_COLOUR_CS)
                bytes_count = 5 * sizeof(payload[0]);
            if (bytes_count && (kind == TALKMAN_COLOUR_CS ||
                !copy(payload, (const void *)(uintptr_t)(node.cfg.data + skip), bytes_count))) {
                if (kind == TALKMAN_COLOUR_LA_BANK)
                    bank = payload[0] & 1;
                if (kind == TALKMAN_COLOUR_GAMMA_BANK)
                    bank = payload[0] & 7;
                uint32_t fnv = 2166136261u;
                const uint8_t *bytes = (const uint8_t *)payload;
                for (unsigned i = 0; i < bytes_count; ++i)
                    fnv = (fnv ^ bytes[i]) * 16777619u;
                unsigned words = bytes_count / 4;
                out[kind] = (struct contrast_observation){
                    .count = out[kind].count + 1, .node = index, .bank = bank,
                    .bytes = bytes_count, .selector_bytes = selector, .fnv = fnv,
                    .first = payload[0], .middle = payload[words/2], .last = payload[words-1],
                };
                if (kind == TALKMAN_COLOUR_WB || kind == TALKMAN_COLOUR_CC)
                    memcpy(out[kind].colour_words, payload, bytes_count);
            }
        }
        if (node.next_size != sizeof(node) || node.next == current)
            return;
        current = node.next;
    }
}

#endif
