/* W13b re16.diagpack: read-only copy of everything the daemon programs into the
 * VFE (register and DMI command lists, so LTM/gamma/CC/LSC tables, bank selects,
 * BF window, demux gain) and of the REG_UPDATE / EPOCH0 events that place them
 * on frames. Nothing is changed; list memory is read with vfe_copy_memory. */
#ifndef TALKMAN_ISP_DIAGPACK_H
#define TALKMAN_ISP_DIAGPACK_H
#include <stdlib.h>
#include <string.h>
#include "../talkman_diagpack.h"
#include "vfe_frame_event_core.h"

#define WINSRGB_SINGLE_REQUEST 0xc00c56c0u /* same as winsrgb_ioctl_diag.h */
#define TKD_ISP_NODES 64u
#define TKD_ISP_CFGS 512u          /* reg_cfg commands per node */
#define TKD_ISP_DATA (128u << 10)  /* bytes of command data per node */

TKD_WRITER(gIspDiag, "isp");
static struct tkd_seen gIspSeen;

static void tkd_isp_list(int fd, const void *argument, int list)
{
    static uint32_t sequence;
    const uint32_t seq = __atomic_add_fetch(&sequence, 1u, __ATOMIC_RELAXED);
    const int saved = errno;
    const void *at = argument;
    for (unsigned node = 0; at && node < TKD_ISP_NODES; node++) {
        struct vfe_list32 n;
        memset(&n, 0, sizeof(n));
        if (vfe_copy_memory(&n, at, list ? sizeof(n) : sizeof(n.cfg)))
            break;
        struct tkd_isp_list r = {seq, (uint32_t)fd, node, n.cfg.num_cfg, n.cfg.cmd_len, 0, 0, 0};
        const uint32_t commands = (uint32_t)n.cfg.num_cfg * sizeof(struct vfe_reg32);
        const uint32_t data = n.cfg.cmd_len;
        uint8_t *copy = NULL;
        if (n.cfg.num_cfg && n.cfg.num_cfg <= TKD_ISP_CFGS && data <= TKD_ISP_DATA)
            copy = (uint8_t *)malloc(commands + data);
        if (copy && !vfe_copy_memory(copy, (const void *)(uintptr_t)n.cfg.commands, commands) &&
            (!data || !vfe_copy_memory(copy + commands, (const void *)(uintptr_t)n.cfg.data, data))) {
            r.hash = tkd_fnv(tkd_fnv(2166136261u, copy, commands), copy + commands, data);
            r.full = (uint32_t)tkd_first_seen(&gIspSeen, &gIspDiag, r.hash);
        } else {
            r.unreadable = 1; /* too large or unreadable: header only */
        }
        const struct iovec v[2] = {{&r, sizeof(r)}, {copy, r.full ? commands + data : 0u}};
        tkd_write_v(&gIspDiag, TKD_ISP_LIST, seq, v, 2);
        free(copy);
        at = list && n.next ? (const void *)(uintptr_t)n.next : NULL;
    }
    errno = saved;
}

/* After a successful VIDIOC_DQEVENT. */
static void tkd_isp_event(const void *argument)
{
    const int saved = errno;
    struct vfe_event32 event;
    struct vfe_event_payload32 payload;
    if (!vfe_copy_memory(&event, argument, sizeof(event)) &&
        (event.type == VFE_KERNEL_REG_UPDATE || event.type == VFE_KERNEL_PIX_EPOCH0)) {
        memcpy(&payload, event.payload, sizeof(payload));
        const struct tkd_isp_event r = {
            event.type == VFE_KERNEL_REG_UPDATE ? 2u : 3u, payload.frame, 0, event.sequence,
            (uint64_t)payload.mono_sec * 1000000u + (uint64_t)payload.mono_usec};
        tkd_write(&gIspDiag, TKD_ISP_EVENT, payload.frame, &r, sizeof(r), NULL, 0);
    }
    errno = saved;
}
#endif
