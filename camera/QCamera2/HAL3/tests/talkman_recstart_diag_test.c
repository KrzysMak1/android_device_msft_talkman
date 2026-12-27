/* Host tests for talkman_recstart_diag.h (Problem B: persist.vendor.camera.talkman.re16.recstartdiag). */
#include <assert.h>
#include <stdio.h>

#include "../talkman_recstart_diag.h"

int main(void)
{
    assert(!talkman_recstart_diag_parse(0, '\0'));
    assert(!talkman_recstart_diag_parse(1, '0'));
    assert(!talkman_recstart_diag_parse(2, '1'));
    assert(talkman_recstart_diag_parse(1, '1'));

    struct talkman_recstart_diag d;
    memset(&d, 0, sizeof(d));

    /* Off by default: never logs, even on anomalies. */
    talkman_recstart_diag_begin(&d, 0);
    assert(!d.enabled && d.session_seq == 1u);
    assert(!talkman_recstart_diag_should_log_req(&d, 1, 1));
    assert(!talkman_recstart_diag_should_log_meta(&d, 1, 1));
    assert(!talkman_recstart_diag_should_log_cb(&d, 1));
    assert(!talkman_recstart_diag_should_log_qbuf(&d, 0, -1));

    /* Enabled: logs bounded start window, suppresses steady-state, always logs anomalies. */
    talkman_recstart_diag_begin(&d, 1);
    assert(d.enabled && d.session_seq == 2u);
    for (unsigned i = 0; i < TALKMAN_RECSTART_WINDOW_FRAMES; ++i)
        assert(talkman_recstart_diag_should_log_req(&d, i == 0, 0));
    assert(!talkman_recstart_diag_should_log_req(&d, 0, 0)); /* steady state quiet */
    assert(talkman_recstart_diag_should_log_req(&d, 0, 1));  /* lazy start still logged */

    for (unsigned i = 0; i < TALKMAN_RECSTART_WINDOW_FRAMES; ++i)
        assert(talkman_recstart_diag_should_log_meta(&d, 0, 0));
    assert(!talkman_recstart_diag_should_log_meta(&d, 0, 0));
    assert(talkman_recstart_diag_should_log_meta(&d, 1, 0)); /* dropped frame always logged */
    assert(talkman_recstart_diag_should_log_meta(&d, 0, 1)); /* skipped dummy always logged */

    for (unsigned i = 0; i < TALKMAN_RECSTART_WINDOW_FRAMES * 2u; ++i)
        assert(talkman_recstart_diag_should_log_cb(&d, 0));
    assert(!talkman_recstart_diag_should_log_cb(&d, 0));
    assert(talkman_recstart_diag_should_log_cb(&d, 1)); /* badFrame < 0 always logged */

    for (unsigned i = 0; i < TALKMAN_RECSTART_WINDOW_FRAMES * 2u; ++i)
        assert(talkman_recstart_diag_should_log_qbuf(&d, 1, 0));
    assert(!talkman_recstart_diag_should_log_qbuf(&d, 1, 0));
    assert(talkman_recstart_diag_should_log_qbuf(&d, 0, 0));  /* lazy start always logged */
    assert(talkman_recstart_diag_should_log_qbuf(&d, 1, -1)); /* qbuf failure always logged */

    puts("PASS talkman_recstart_diag");
    return 0;
}
