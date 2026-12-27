/* Cheap, opt-in diagnostic for recording-start frame loss in HAL3.
 *
 * Switch: persist.vendor.camera.talkman.re16.recstartdiag=1 (default off).
 * Read-only logging only; never mutates request/buffer/stream state.
 * Bounded per session so steady-state recording incurs zero log overhead.
 * NOT 1:1 with Windows (Android HAL3 diagnostic). */
#ifndef TALKMAN_RECSTART_DIAG_H
#define TALKMAN_RECSTART_DIAG_H

#include <stdint.h>
#include <string.h>

#define TALKMAN_RECSTART_DIAG_PROP "persist.vendor.camera.talkman.re16.recstartdiag"
#define TALKMAN_RECSTART_WINDOW_FRAMES 8u

struct talkman_recstart_diag {
    unsigned enabled;
    uint32_t session_seq;
    unsigned req_logged;
    unsigned meta_logged;
    unsigned cb_logged;
    unsigned qbuf_logged;
};

static inline int talkman_recstart_diag_parse(int len, char value)
{
    return len == 1 && value == '1';
}

static inline void talkman_recstart_diag_begin(struct talkman_recstart_diag *d,
                                               int enabled)
{
    if (!d)
        return;
    const uint32_t next_seq = d->session_seq + 1u;
    memset(d, 0, sizeof(*d));
    d->enabled = enabled ? 1u : 0u;
    d->session_seq = next_seq;
}

static inline int talkman_recstart_diag_should_log_req(struct talkman_recstart_diag *d,
                                                       int first_req,
                                                       int lazy_start)
{
    if (!d || !d->enabled)
        return 0;
    if (first_req || lazy_start) {
        if (d->req_logged < TALKMAN_RECSTART_WINDOW_FRAMES + 4u) {
            ++d->req_logged;
            return 1;
        }
        return 0;
    }
    if (d->req_logged < TALKMAN_RECSTART_WINDOW_FRAMES) {
        ++d->req_logged;
        return 1;
    }
    return 0;
}

static inline int talkman_recstart_diag_should_log_meta(struct talkman_recstart_diag *d,
                                                        int dropped,
                                                        int skipped_dummy)
{
    if (!d || !d->enabled)
        return 0;
    if (dropped || skipped_dummy)
        return 1;
    if (d->meta_logged < TALKMAN_RECSTART_WINDOW_FRAMES) {
        ++d->meta_logged;
        return 1;
    }
    return 0;
}

static inline int talkman_recstart_diag_should_log_cb(struct talkman_recstart_diag *d,
                                                      int bad_frame)
{
    if (!d || !d->enabled)
        return 0;
    if (bad_frame)
        return 1;
    if (d->cb_logged < TALKMAN_RECSTART_WINDOW_FRAMES * 2u) {
        ++d->cb_logged;
        return 1;
    }
    return 0;
}

static inline int talkman_recstart_diag_should_log_qbuf(struct talkman_recstart_diag *d,
                                                        int was_active,
                                                        int qbuf_rc)
{
    if (!d || !d->enabled)
        return 0;
    if (!was_active || qbuf_rc != 0)
        return 1;
    if (d->qbuf_logged < TALKMAN_RECSTART_WINDOW_FRAMES * 2u) {
        ++d->qbuf_logged;
        return 1;
    }
    return 0;
}

#endif
