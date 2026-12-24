#ifndef TALKMAN_AF_RESTORE_SOF_PROGRESS_H
#define TALKMAN_AF_RESTORE_SOF_PROGRESS_H

#include "af_lens_frame.h"

/* Independent observation of real SOF delivery while no process callback
 * reaches the restored native configuration. Not a time or frame-id delta. */
struct af_restore_sof_progress {
    uint32_t last_sof, without_process;
};

static inline void af_restore_sof_reset(struct af_restore_sof_progress *p, uint32_t sof)
{
    p->last_sof = sof;
    p->without_process = 0;
}

/* Caller resets on each actual process callback/restore/readout and leaves
 * the phase after exceeding the existing finite budget (120). Count one
 * observed advancing SOF, never guessed intermediate frame ids. */
static inline int af_restore_sof_advance(struct af_restore_sof_progress *p,
                                         uint32_t sof, uint32_t limit)
{
    if (!af_frame_after(sof, p->last_sof))
        return 0;
    p->last_sof = sof;
    return ++p->without_process > limit;
}

#endif
