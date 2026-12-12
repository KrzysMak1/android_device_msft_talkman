#ifndef TALKMAN_AF_FLAT_GUARD_H
#define TALKMAN_AF_FLAT_GUARD_H
/* CAF flat-FV guard (persist.camera.talkman.cafsweep=1, default off).
 *
 * Problem (RE16 B1): the original NIPS search compares focus-value (FV)
 * changes in percent against fixed thresholds (searcher constants 0.5 % and
 * 2 % at +0x20/+0x28, qccamcore8992.sys 0x4f4814/0x4f4c5c/0x4f4d64). Near the
 * infinity stop of a strongly defocused scene the FV is almost flat, so the
 * +-18 DAC coarse steps are decided by frame noise: the engine reverses on
 * noise and may report "focused" (state 4) on an accidental maximum a few DAC
 * from the start. Windows resolves this with PDAF (not active here).
 *
 * Guard: watch the settled FV of the engine-driven search. When the engine
 * reports focused although the visited FV was flat over a narrow lens span,
 * take control of the lens for one coarse sweep (infinity .. macro), pick the
 * FV maximum (parabolic refinement) and ask the worker to restart the engine
 * there. A scene without a clear maximum is left alone and latched until the
 * FV level changes. Pure logic: no I/O, no engine access (host testable). */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AFG_MAX_SAMPLES 24
#define AFG_MAX_STEPS 40

enum afg_phase { AFG_IDLE = 0, AFG_SWEEP, AFG_RETURN, AFG_LATCHED };
enum { AFG_OVERRIDE = 1, AFG_RESET_ENGINE = 2 };

struct afg_config {
    int enabled;
    double flat_ratio;     /* (max-min)/max of the visited FV below this = flat  */
    double prominence;     /* (best-min)/best contrast of the sweep needed to accept */
    double rearm_change;   /* relative FV change that re-arms a latched guard    */
    uint32_t max_span;     /* visited DAC span still counted as "stayed near"    */
    uint32_t step;         /* sweep DAC step                                     */
    uint32_t lo, hi;       /* sweep range (infinity .. macro of this module)     */
    uint32_t settle_delay; /* ms handed to the HAL with every move               */
    unsigned frames_per_point;
    unsigned arrive_timeout;
};

struct afg_sample { uint32_t pos; double fv; };

struct afg_state {
    struct afg_config cfg;
    enum afg_phase phase;
    struct afg_sample seen[AFG_MAX_SAMPLES];
    unsigned seen_n;
    uint32_t prev_state;
    uint32_t origin;               /* engine terminal position before sweep   */
    uint32_t plan[AFG_MAX_STEPS];
    double plan_fv[AFG_MAX_STEPS];
    unsigned plan_n, plan_i, plan_got, wait;
    int settled;                   /* first frame at a new point is skipped   */
    int term_pending;              /* engine said "focused" on a busy frame     */
    double acc;
    uint32_t target;
    double latch_ref;
    int latch_ref_set;
    unsigned sweeps;
};

static inline void afg_defaults(struct afg_config *c, uint32_t lo, uint32_t hi)
{
    memset(c, 0, sizeof(*c));
    c->enabled = 0;
    c->flat_ratio = 0.20;
    c->prominence = 0.10;
    c->rearm_change = 0.30;
    c->max_span = 80;
    c->step = 40;
    c->lo = lo;
    c->hi = hi;
    c->settle_delay = 20;
    c->frames_per_point = 2;
    c->arrive_timeout = 12;
}

static inline void afg_reset(struct afg_state *g, const struct afg_config *c)
{
    memset(g, 0, sizeof(*g));
    g->cfg = *c;
    g->phase = AFG_IDLE;
}

/* Brightness-normalised FV of one BF frame; 0 when the frame carries no
 * usable signal. sum[]/sharp[] are the raw per-cell values of `channels`
 * planes (plane stride `stride` cells), `cells` used per plane. */
static inline double afg_frame_fv(const uint32_t *sum, const uint64_t *sharp,
                                  unsigned stride, unsigned cells, unsigned channels)
{
    double s = 0, t = 0;
    for (unsigned c = 0; c < channels; ++c)
        for (unsigned i = 0; i < cells; ++i) {
            s += (double)sharp[c * stride + i];
            t += (double)sum[c * stride + i];
        }
    return t > 0 ? s / t : 0;
}

static inline void afg_add_seen(struct afg_state *g, uint32_t pos, double fv)
{
    for (unsigned i = 0; i < g->seen_n; ++i)
        if (g->seen[i].pos == pos) { g->seen[i].fv = fv; return; }
    if (g->seen_n == AFG_MAX_SAMPLES) {
        memmove(g->seen, g->seen + 1, (AFG_MAX_SAMPLES - 1) * sizeof(g->seen[0]));
        g->seen_n--;
    }
    g->seen[g->seen_n].pos = pos;
    g->seen[g->seen_n].fv = fv;
    g->seen_n++;
}

/* Spread/span of the engine-driven visits. Returns 1 when flat. */
static inline int afg_visited_flat(const struct afg_state *g, double *spread, uint32_t *span)
{
    *spread = 0;
    *span = 0;
    if (g->seen_n < 3) return 0;
    double lo = g->seen[0].fv, hi = lo;
    uint32_t pmin = g->seen[0].pos, pmax = pmin;
    for (unsigned i = 1; i < g->seen_n; ++i) {
        if (g->seen[i].fv < lo) lo = g->seen[i].fv;
        if (g->seen[i].fv > hi) hi = g->seen[i].fv;
        if (g->seen[i].pos < pmin) pmin = g->seen[i].pos;
        if (g->seen[i].pos > pmax) pmax = g->seen[i].pos;
    }
    *spread = hi > 0 ? (hi - lo) / hi : 0;
    *span = pmax - pmin;
    return hi > 0 && *spread < g->cfg.flat_ratio && *span <= g->cfg.max_span;
}

/* Sweep decision: returns 1 and sets *peak when an FV maximum with enough
 * prominence exists. *prom receives the measured prominence. */
static inline int afg_decide(const struct afg_state *g, uint32_t *peak, double *prom)
{
    const unsigned n = g->plan_n;
    *peak = g->origin;
    *prom = 0;
    if (n < 3) return 0;
    double smooth[AFG_MAX_STEPS];
    unsigned best = 0;
    for (unsigned i = 0; i < n; ++i) {
        double v = g->plan_fv[i], w = 1;
        if (i) { v += g->plan_fv[i - 1]; w++; }
        if (i + 1 < n) { v += g->plan_fv[i + 1]; w++; }
        smooth[i] = v / w;
        if (smooth[i] > smooth[best]) best = i;
    }
    /* the smoothed maximum names the neighbourhood; take the raw maximum of it */
    unsigned raw = best;
    if (best && g->plan_fv[best - 1] > g->plan_fv[raw]) raw = best - 1;
    if (best + 1 < n && g->plan_fv[best + 1] > g->plan_fv[raw]) raw = best + 1;
    best = raw;
    /* contrast of the sweep: how far the maximum stands above its floor */
    double floor_fv = g->plan_fv[0];
    for (unsigned i = 1; i < n; ++i)
        if (g->plan_fv[i] < floor_fv) floor_fv = g->plan_fv[i];
    const double top = g->plan_fv[best];
    *prom = top > 0 ? (top - floor_fv) / top : 0;
    double p = (double)g->plan[best];
    if (best && best + 1 < n) {
        const double a = g->plan_fv[best - 1], b = g->plan_fv[best], c = g->plan_fv[best + 1];
        const double d = a - 2 * b + c;
        if (d < 0) {
            double off = 0.5 * (a - c) / d;
            if (off > 0.5) off = 0.5;
            if (off < -0.5) off = -0.5;
            p += off * (double)(g->plan[best + 1] - g->plan[best - 1]) / 2.0;
        }
    }
    *peak = (uint32_t)(p + 0.5);
    /* a maximum on the sweep edge is only a slope: the sweep proves nothing */
    return *prom >= g->cfg.prominence && top > 0 && best > 0 && best + 1 < n;
}

static inline void afg_build_plan(struct afg_state *g)
{
    /* the plan must always reach hi: raise the step so that at most
     * AFG_MAX_STEPS-1 points are needed, then close the range exactly on hi */
    const uint32_t lo = g->cfg.lo, hi = g->cfg.hi > g->cfg.lo ? g->cfg.hi : g->cfg.lo;
    const uint32_t span = hi - lo;
    uint32_t step = g->cfg.step ? g->cfg.step : 40u;
    const uint32_t min_step = (span + (AFG_MAX_STEPS - 2) - 1) / (AFG_MAX_STEPS - 2);
    if (step < min_step) step = min_step;
    g->plan_n = 0;
    for (uint32_t p = lo; p < hi && g->plan_n < AFG_MAX_STEPS - 1; p += step)
        g->plan[g->plan_n++] = p;
    g->plan[g->plan_n++] = hi;
    g->plan_i = g->plan_got = g->wait = 0;
    g->settled = 0;
    g->acc = 0;
}

static inline void afg_note(char *note, unsigned size, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static inline void afg_note(char *note, unsigned size, const char *fmt, ...)
{
    va_list ap;
    if (!note || !size) return;
    va_start(ap, fmt);
    vsnprintf(note, size, fmt, ap);
    va_end(ap);
}

/* The bridge withholds the public terminal decision of a busy (lens moving)
 * frame and replays it later without asking the engine again, so the engine
 * state 4 may only ever be seen on a busy frame. Record it for the next
 * settled frame. */
static inline void afg_busy(struct afg_state *g, uint32_t engine_state)
{
    if (!g->cfg.enabled || g->phase != AFG_IDLE) return;
    if (engine_state == 4) g->term_pending = 1;
    else if (engine_state == 1 || engine_state == 2) g->term_pending = 0;
}

static inline void afg_latch(struct afg_state *g)
{
    g->phase = AFG_LATCHED;
    g->latch_ref_set = 0;
    g->prev_state = 0;
    g->seen_n = 0;
}

/* One settled CAF frame.
 *   physical  lens DAC of this frame (as acknowledged by the HAL)
 *   fv        afg_frame_fv() of the frame (<=0 = unusable, frame ignored)
 *   result    engine result[0..3] = state, action, target, delay (in/out)
 *   note      optional one-line event description for the log (cleared first)
 * Returns a bitmask: AFG_OVERRIDE  result[] now carries the guard's command,
 *                    AFG_RESET_ENGINE the worker must reset the engine now
 *                    (result[] then asks for "searching, no move"). */
static inline unsigned afg_step(struct afg_state *g, uint32_t physical, double fv,
                                uint32_t result[4], char *note, unsigned note_size)
{
    if (note && note_size) note[0] = 0;
    if (!g->cfg.enabled || fv <= 0) return 0;
    const uint32_t engine_state = result[0];

    if (g->phase == AFG_LATCHED) {
        if (engine_state == 4) {
            g->latch_ref = fv;
            g->latch_ref_set = 1;
        } else if (g->latch_ref_set &&
                   fabs(fv - g->latch_ref) > g->cfg.rearm_change * g->latch_ref) {
            afg_note(note, note_size, "rearm fv=%.5f ref=%.5f", fv, g->latch_ref);
            g->phase = AFG_IDLE;
            g->seen_n = 0;
            g->prev_state = engine_state;
        }
        return 0;
    }
    if (g->phase == AFG_IDLE) {
        if (g->prev_state == 4 && engine_state != 4 && !g->term_pending) g->seen_n = 0; /* new search */
        afg_add_seen(g, physical, fv);
        /* focused now, or focused on an earlier busy frame and still
         * focused/monitoring (4/6) on this settled one */
        const int terminal = (engine_state == 4 && g->prev_state != 4) ||
                             (g->term_pending && (engine_state == 4 || engine_state == 6));
        if (engine_state != 4 && !(g->term_pending && engine_state == 6)) g->term_pending = 0;
        if (terminal) {
            g->term_pending = 0;
            double spread = 0;
            uint32_t span = 0;
            if (afg_visited_flat(g, &spread, &span)) {
                g->origin = physical;
                afg_build_plan(g);
                afg_note(note, note_size,
                         "start origin=%u visited=%u spread=%.4f span=%u points=%u",
                         (unsigned)physical, g->seen_n, spread, (unsigned)span, g->plan_n);
                g->phase = AFG_SWEEP;
                g->target = g->plan[0];
                g->sweeps++;
            }
        }
        g->prev_state = engine_state;
        if (g->phase != AFG_SWEEP) return 0;
    } else if (g->phase == AFG_SWEEP) {
        if (physical == g->target) {
            if (!g->settled) {
                g->settled = 1;
            } else {
                g->acc += fv;
                if (++g->plan_got >= g->cfg.frames_per_point) {
                    g->plan_fv[g->plan_i] = g->acc / g->plan_got;
                    afg_note(note, note_size, "point pos=%u fv=%.6f",
                             (unsigned)g->plan[g->plan_i], g->plan_fv[g->plan_i]);
                    g->acc = 0;
                    g->plan_got = 0;
                    g->wait = 0;
                    g->settled = 0;
                    if (++g->plan_i >= g->plan_n) {
                        uint32_t peak = 0;
                        double prom = 0;
                        const int ok = afg_decide(g, &peak, &prom);
                        g->target = ok ? peak : g->origin;
                        g->phase = AFG_RETURN;
                        g->wait = 0;
                        const size_t used = strlen(note ? note : "");
                        if (note && used < note_size)
                            afg_note(note + used, note_size - (unsigned)used,
                                     " | done accept=%d peak=%u contrast=%.4f target=%u",
                                     ok, (unsigned)peak, prom, (unsigned)g->target);
                    } else {
                        g->target = g->plan[g->plan_i];
                    }
                }
            }
        } else if (++g->wait > g->cfg.arrive_timeout) {
            afg_note(note, note_size, "abort reason=lens-not-arrived target=%u physical=%u",
                     (unsigned)g->target, (unsigned)physical);
            afg_latch(g);
            result[0] = 1; result[1] = 0; result[2] = 0xffffffffu; result[3] = 0;
            return AFG_OVERRIDE | AFG_RESET_ENGINE;
        }
    } else if (g->phase == AFG_RETURN) {
        if (physical == g->target) {
            afg_note(note, note_size, "released target=%u", (unsigned)g->target);
            afg_latch(g);
            result[0] = 1; result[1] = 0; result[2] = 0xffffffffu; result[3] = 0;
            return AFG_OVERRIDE | AFG_RESET_ENGINE;
        }
        if (++g->wait > g->cfg.arrive_timeout) {
            afg_note(note, note_size, "abort reason=return-not-arrived target=%u physical=%u",
                     (unsigned)g->target, (unsigned)physical);
            afg_latch(g);
            result[0] = 1; result[1] = 0; result[2] = 0xffffffffu; result[3] = 0;
            return AFG_OVERRIDE | AFG_RESET_ENGINE;
        }
    }
    /* the guard owns the lens while it sweeps or returns */
    result[0] = 1;
    result[1] = 2;
    result[2] = g->target;
    result[3] = g->cfg.settle_delay;
    return AFG_OVERRIDE;
}

#endif
