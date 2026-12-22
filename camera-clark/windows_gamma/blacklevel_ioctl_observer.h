#ifndef TALKMAN_BLACKLEVEL_IOCTL_OBSERVER_H
#define TALKMAN_BLACKLEVEL_IOCTL_OBSERVER_H

#include "isp_ioctl_capture.h"

enum blacklevel_block {
    BLACKLEVEL_BPC,
    BLACKLEVEL_LINEAR,
    BLACKLEVEL_BLOCK_COUNT,
};

struct blacklevel_write {
    unsigned node;
    enum blacklevel_block block;
    uint32_t words[4];
    uint32_t lut_hash;
};

static void blacklevel_extract_writes(const void *head,
        int (*copy)(void *, const void *, size_t),
        void (*emit)(const struct blacklevel_write *, void *), void *context)
{
    /* Clark bpc44 trigger descriptor at ELF +0x1f10 and linearization40
     * trigger descriptor array at ELF +0x1cc0 (unmodified library). */
    static const struct vfe_reg32 bpc = {0x444, 0, 0x10, 0};
    static const struct vfe_reg32 linear[] = {
        {0x910, 0, 4, 1}, {0x914, 4, 4, 1}, {12, 8, 0x90, 5},
        {0x910, 0x98, 4, 1}, {0x914, 0x9c, 4, 1}, {0x37c, 0xa0, 0x44, 0},
    };
    uintptr_t current = (uintptr_t)head;
    for (unsigned index = 0; index < 100 && current; ++index) {
        struct vfe_list32 node;
        if (copy(&node, (const void *)current, sizeof(node)))
            return;

        struct blacklevel_write write = {.node = index};
        struct vfe_reg32 commands[sizeof(linear) / sizeof(*linear)];
        const void *desc = (const void *)(uintptr_t)node.cfg.commands;
        const void *data = (const void *)(uintptr_t)node.cfg.data;
        if (node.cfg.num_cfg == 1 && node.cfg.cmd_len == sizeof(write.words) &&
            !copy(commands, desc, sizeof(bpc)) && !memcmp(commands, &bpc, sizeof(bpc)) &&
            !copy(write.words, data, sizeof(write.words))) {
            write.block = BLACKLEVEL_BPC;
            emit(&write, context);
        } else if (node.cfg.num_cfg == sizeof(linear) / sizeof(*linear) &&
                   node.cfg.cmd_len == 0xe4 &&
                   !copy(commands, desc, sizeof(linear)) &&
                   !memcmp(commands, linear, sizeof(linear))) {
            uint32_t payload[0xe4 / sizeof(uint32_t)];
            if (!copy(payload, data, sizeof(payload))) {
                write.block = BLACKLEVEL_LINEAR;
                write.lut_hash = 2166136261u;
                const uint8_t *lut = (const uint8_t *)(payload + 2);
                for (unsigned i = 0; i < 0x90; ++i)
                    write.lut_hash = (write.lut_hash ^ lut[i]) * 16777619u;
                for (unsigned i = 0; i < 4; ++i)
                    write.words[i] = payload[0xa4 / 4 + 4 * i];
                emit(&write, context);
            }
        }

        if (node.next_size != sizeof(node) || node.next == current)
            return;
        current = node.next;
    }
}

#endif
