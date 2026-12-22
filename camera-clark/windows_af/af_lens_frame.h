#ifndef TALKMAN_AF_LENS_FRAME_H
#define TALKMAN_AF_LENS_FRAME_H

#include <stdint.h>

/* The native SOF notification is a delivery boundary. Discard its first
 * post-ACK frame too, since that SOF could have queued during the ioctl. */
struct af_lens_frame {
    uint32_t before_move;
    uint32_t discard_through;
    int waiting_for_sof;
};

static inline int af_frame_after(uint32_t frame, uint32_t previous)
{
    return frame && (int32_t)(frame - previous) > 0;
}

static inline void af_lens_frame_arm(struct af_lens_frame *gate, uint32_t sof, uint32_t bf)
{
    gate->before_move = af_frame_after(bf, sof) ? bf : sof;
    gate->discard_through = 0;
    gate->waiting_for_sof = 1;
}

static inline void af_lens_frame_sof(struct af_lens_frame *gate, uint32_t frame)
{
    if (gate->waiting_for_sof && af_frame_after(frame, gate->before_move)) {
        gate->discard_through = frame;
        gate->waiting_for_sof = 0;
    }
}

static inline int af_lens_frame_accept(const struct af_lens_frame *gate, uint32_t frame)
{
    return !gate->waiting_for_sof &&
           (!gate->discard_through || af_frame_after(frame, gate->discard_through));
}

#endif
