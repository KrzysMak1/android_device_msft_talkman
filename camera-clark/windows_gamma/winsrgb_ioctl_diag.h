#ifndef TALKMAN_WINSRGB_IOCTL_DIAG_H
#define TALKMAN_WINSRGB_IOCTL_DIAG_H

#include "isp_ioctl_capture.h"

#define WINSRGB_SINGLE_REQUEST 0xc00c56c0u
#define WINSRGB_MAX_WORDS 13

struct winsrgb_write {
    unsigned node, command, type, offset, words;
    uint32_t values[WINSRGB_MAX_WORDS];
    uint32_t mask;
};

typedef int (*winsrgb_copy_fn)(void *, const void *, size_t);
typedef void (*winsrgb_emit_fn)(const struct winsrgb_write *, void *);

static inline int winsrgb_range(uint32_t addr, uint32_t size)
{
    return addr && (uint64_t)addr + size <= 0x100000000ull;
}

/* Log even partial or masked writes so a later writer cannot disappear from
 * a trace just because its descriptor differs from the native WB40/CC40. */
static inline int winsrgb_scan_config(const struct vfe_cfg32 *config, unsigned node,
                                      winsrgb_copy_fn copy, winsrgb_emit_fn emit, void *ctx)
{
    static const struct { uint32_t start, end; } ranges[] = {
        {0x18, 0x1c},   /* VFE44 module enable */
        {0x588, 0x59c}, /* CAC/WB */
        {0x5d0, 0x604}, /* CC40 */
    };
    if (!config->num_cfg || config->num_cfg > 64 ||
        !winsrgb_range(config->commands, config->num_cfg * sizeof(struct vfe_reg32)))
        return 1;

    for (unsigned i = 0; i < config->num_cfg; ++i) {
        struct vfe_reg32 reg;
        const uint32_t address = config->commands + i * sizeof(reg);
        if (copy(&reg, (const void *)(uintptr_t)address, sizeof(reg)))
            return 1;
        if (reg.type == 3) {
            /* The same 16-byte union stores mask and value in these fields. */
            for (unsigned j = 0; j < sizeof(ranges) / sizeof(*ranges); ++j) {
                if (reg.offset >= ranges[j].start && reg.offset < ranges[j].end) {
                    const struct winsrgb_write write = {
                        .node = node, .command = i, .type = reg.type,
                        .offset = reg.offset, .words = 1, .values = {reg.length},
                        .mask = reg.data_offset,
                    };
                    emit(&write, ctx);
                }
            }
            continue;
        }
        if (reg.type > 1)
            continue;
        if (!reg.length || ((reg.offset | reg.length | reg.data_offset) & 3) ||
            (uint64_t)reg.offset + reg.length > 0x100000000ull ||
            (uint64_t)reg.data_offset + reg.length > config->cmd_len ||
            !winsrgb_range(config->data, config->cmd_len))
            return 1;

        for (unsigned j = 0; j < sizeof(ranges) / sizeof(*ranges); ++j) {
            const uint32_t first = reg.offset > ranges[j].start ? reg.offset : ranges[j].start;
            const uint64_t end = (uint64_t)reg.offset + reg.length;
            const uint32_t limit = end < ranges[j].end ? (uint32_t)end : ranges[j].end;
            if (first >= limit)
                continue;
            const uint32_t data = config->data + reg.data_offset + (first - reg.offset);
            struct winsrgb_write write = {
                .node = node, .command = i, .type = reg.type, .offset = first,
                .words = (limit - first) / sizeof(uint32_t),
            };
            if (copy(write.values, (const void *)(uintptr_t)data, limit - first))
                return 1;
            emit(&write, ctx);
        }
    }
    return 0;
}

/* Return nonzero for an incomplete walk. Previously observed entries are
 * retained and identified by the same ioctl sequence in the caller's log. */
static inline int winsrgb_scan_ioctl(const void *argument, int list, winsrgb_copy_fn copy,
                                     winsrgb_emit_fn emit, void *ctx)
{
    uint32_t seen[100];
    uintptr_t current = (uintptr_t)argument;
    for (unsigned i = 0; i < sizeof(seen) / sizeof(*seen); ++i) {
        if (!current)
            return 1;
        for (unsigned j = 0; j < i; ++j)
            if (seen[j] == current)
                return 1;
        seen[i] = current;
        struct vfe_list32 node = {0};
        size_t bytes = list ? sizeof(node) : sizeof(node.cfg);
        if (copy(&node, (const void *)current, bytes) ||
            winsrgb_scan_config(&node.cfg, i, copy, emit, ctx))
            return 1;
        if (!node.next)
            return 0;
        if (node.next_size != sizeof(node))
            return 1;
        current = node.next;
    }
    return 1;
}

#endif
