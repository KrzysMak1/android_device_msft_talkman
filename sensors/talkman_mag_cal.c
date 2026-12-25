/*
 * See talkman_mag_cal.h and README.md.
 *
 * The order of every floating point operation is significant: it reproduces the
 * rounding of the original ARM code. Do not "simplify" expressions.
 */
#include "talkman_mag_cal.h"

#include <float.h>
#include <math.h>
#include <string.h>

/* ---------------------------------------------------------------- constants */

/* relative radial residual limits for the three quality classes */
#define RESIDUAL_CLASS_A 0.03f
#define RESIDUAL_CLASS_B 0.05f
#define RESIDUAL_CLASS_C 0.07f

#define MARGIN_CLASS_A 5
#define MARGIN_CLASS_B 10
#define MARGIN_CLASS_C 15
#define MARGIN_POOR    90
#define MARGIN_NONE    180

/* populated orientation bins needed for class A / B / C */
static const uint16_t bins_for_new_fit[3] = {8, 7, 5};   /* fresh sphere fit */
static const uint16_t bins_for_old_offset[3] = {4, 3, 3};/* kept offset, new radius */

#define BINS_REFERENCE     7      /* numerator of the coverage part of the score */
#define RADIUS_MIN         15.0f  /* plausible geomagnetic field, microtesla */
#define RADIUS_MAX         80.0f
#define GOOD_MARGIN        15.0f  /* above this every full window is re-fitted */
#define REFIT_GROWTH       0.2f   /* residual growth that forces a re-fit */
#define KEEP_RESIDUAL      0.07f  /* old solution still explains the data */
#define KEEP_RESIDUAL_STEP 0.12f  /* relaxed limit per missing bin (+1) */
#define KEEP_MIN_BINS      3
#define REJECT_PATIENCE    10     /* estimates without agreement before 180 */
#define FIT_BLEND          0.0f   /* weight of the old offset in a new fit */
#define DET_MIN            2.22044604925e-14f
#define POLE_COS           0.85f  /* |cos| above this counts as a pole bin */
#define BIN_FRACTION       (1.0f / 14.0f)
#define ORIENT_BINS        14     /* 8 octants + 6 poles */

#define LOAD_MARGIN_LIMIT  MARGIN_POOR /* stored margin must be below this */

/* A Q16 gauss int32 can never exceed this many microtesla. */
#define INPUT_LIMIT 3.3e6f

const int32_t talkman_mag_matrix_lumia950[9] = {
    10278, -496,   57,
     -347, 9472,    9,
     -234, -159, 10289,
};

/* ------------------------------------------------------------------ helpers */

static float fixed_to_float(int32_t v)
{
    return (float)v / 10000.0f;
}

static int32_t float_to_fixed(float v)
{
    if (v < 0.0f) {
        if (v < -429496.72f)
            return INT32_MIN;
        float t = v * 10000.0f - 0.5f;
        if (t <= -2147483648.0f)
            return INT32_MIN;
        return (int32_t)t;
    }
    if (v > 429496.72f)
        return INT32_MAX;
    float t = v * 10000.0f + 0.5f;
    if (isnan(t))
        return 0;
    if (t >= 2147483648.0f)
        return INT32_MAX;
    return (int32_t)t;
}

static float square(float v)
{
    return isnan(v) ? NAN : v * v;
}

static float norm2(float x, float y, float z)
{
    float sum = square(y) + square(x);
    return sum + square(z);
}

static float mean_of(const float v[TMC_WINDOW])
{
    float sum = v[0];
    for (int i = 1; i < TMC_WINDOW; i++)
        sum += v[i];
    return sum / (float)TMC_WINDOW;
}

/* RMS of (v[i] - centre) */
static float rms_about(const float v[TMC_WINDOW], float centre)
{
    float e[TMC_WINDOW];
    for (int i = 0; i < TMC_WINDOW; i++)
        e[i] = square(v[i] - centre);
    return sqrtf(mean_of(e));
}

/* -------------------------------------------------- 3x3 linear algebra */

/* Determinant by LU with partial pivoting. m is consumed in memory order, i.e.
 * the factorisation sees the transpose, which only matters for rounding. */
static float determinant3(const float in[9])
{
    float a[9];
    int pivot[2] = {1, 2};
    memcpy(a, in, sizeof a);

    for (int j = 0; j < 2; j++) {
        int diag = 4 * j;
        int p = 0;
        float best = fabsf(a[diag]);
        for (int k = 1; k < 3 - j; k++) {
            float v = fabsf(a[diag + k]);
            if (v > best) {
                p = k;
                best = v;
            }
        }
        if (a[diag + p] != 0.0f) {
            if (p != 0) {
                pivot[j] = p + j + 1;
                for (int c = 0; c < 3; c++) {
                    float t = a[j + 3 * c];
                    a[j + 3 * c] = a[j + p + 3 * c];
                    a[j + p + 3 * c] = t;
                }
            }
            for (int i = j + 1; i < 3; i++)
                a[3 * j + i] = a[3 * j + i] / a[diag];
        }
        for (int c = j + 1; c < 3; c++) {
            float u = a[j + 3 * c];
            if (u != 0.0f)
                for (int i = j + 1; i < 3; i++)
                    a[i + 3 * c] = a[i + 3 * c] - a[i + 3 * j] * u;
        }
    }

    float det = a[0] * a[4];
    det = det * a[8];
    bool negate = pivot[0] > 1;
    if (pivot[1] > 2)
        negate = !negate;
    return negate ? -det : det;
}

/* Solve A x = b; A is read column major from memory. */
static void solve3(const float in[9], const float b[3], float x[3])
{
    float a[9];
    int p = 0, q = 1, r = 2;
    memcpy(a, in, sizeof a);

    float best = fabsf(in[0]);
    if (fabsf(in[1]) > best) {
        p = 1;
        q = 0;
        best = fabsf(in[1]);
    }
    if (fabsf(in[2]) > best) {
        p = 2;
        q = 1;
        r = 0;
    }

    a[q] = in[q] / in[p];
    a[r] = a[r] / a[p];
    a[q + 3] = a[q + 3] - a[q] * a[p + 3];
    a[r + 3] = a[r + 3] - a[r] * a[p + 3];
    a[q + 6] = a[q + 6] - a[q] * a[p + 6];
    a[r + 6] = a[r + 6] - a[r] * a[p + 6];

    if (fabsf(a[r + 3]) > fabsf(a[q + 3])) {
        int t = q;
        q = r;
        r = t;
    }

    float m = a[r + 3] / a[q + 3];
    float u22 = a[r + 6] - m * a[q + 6];
    float bp = b[p];

    float rb = b[r] - a[r] * bp;
    float qb = b[q] - a[q] * bp;
    float x2 = (rb - qb * m) / u22;
    float x1 = (qb - x2 * a[q + 6]) / a[q + 3];
    float t = bp - x2 * a[p + 6];
    float x0 = (t - x1 * a[p + 3]) / a[p];

    x[0] = x0;
    x[1] = x1;
    x[2] = x2;
}

/* -------------------------------------------------------------- sphere fit */

typedef struct {
    float offset[3];
    float radius;
    float residual;   /* relative RMS */
    int status;       /* 1 fitted, 0 degenerate, -1 not attempted */
} sphere_fit;

static void fit_none(sphere_fit *f, int status)
{
    f->offset[0] = f->offset[1] = f->offset[2] = 0.0f;
    f->radius = -1.0f;
    f->residual = INFINITY;
    f->status = status;
}

/*
 * Algebraic sphere fit: with d = x - mean,
 *   2 cov(x) c = mean(d * |x|^2)
 * gives the centre c; the radius is the RMS distance from c.
 */
static void fit_sphere(float win[3][TMC_WINDOW], const float prev[3],
                       float prev_residual, sphere_fit *f)
{
    float mean[3], d[3][TMC_WINDOW], tmp[TMC_WINDOW];
    float cov[9], rhs[3], c[3];

    fit_none(f, 1);

    for (int k = 0; k < 3; k++) {
        mean[k] = mean_of(win[k]);
        for (int i = 0; i < TMC_WINDOW; i++)
            d[k][i] = win[k][i] - mean[k];
    }
    for (int j = 0; j < 3; j++) {
        for (int k = 0; k < 3; k++) {
            float sum = 0.0f;
            for (int i = 0; i < TMC_WINDOW; i++)
                sum += d[k][i] * win[j][i];
            cov[3 * k + j] = sum;
        }
    }
    for (int i = 0; i < 9; i++)
        cov[i] = cov[i] * 2.0f / (float)TMC_WINDOW;

    if (determinant3(cov) < DET_MIN) {
        f->status = 0;
        return;
    }

    for (int i = 0; i < TMC_WINDOW; i++)
        tmp[i] = norm2(win[0][i], win[1][i], win[2][i]);
    for (int k = 0; k < 3; k++) {
        float sum = 0.0f;
        for (int i = 0; i < TMC_WINDOW; i++)
            sum += tmp[i] * d[k][i];
        rhs[k] = sum / (float)TMC_WINDOW;
    }
    solve3(cov, rhs, c);

    for (int i = 0; i < TMC_WINDOW; i++)
        tmp[i] = norm2(win[0][i] - c[0], win[1][i] - c[1], win[2][i] - c[2]);
    f->radius = sqrtf(mean_of(tmp));
    if (!(f->radius > 0.0f)) {
        f->status = 0;
        return;
    }

    if (prev_residual < INFINITY)
        for (int k = 0; k < 3; k++)
            c[k] = c[k] + (prev[k] - c[k]) * FIT_BLEND;
    memcpy(f->offset, c, sizeof c);

    for (int i = 0; i < TMC_WINDOW; i++)
        tmp[i] = sqrtf(norm2(win[0][i] - c[0], win[1][i] - c[1], win[2][i] - c[2]));
    f->residual = rms_about(tmp, f->radius) / f->radius;
}

/* ------------------------------------------------------ orientation coverage */

/* Number of orientation bins (8 octants, 6 poles) holding more than 1/14 of the
 * most populated bin, seen from the centre `c`. */
static uint16_t coverage(float win[3][TMC_WINDOW], const float c[3])
{
    float hist[ORIENT_BINS] = {0};

    for (int i = 0; i < TMC_WINDOW; i++) {
        float d[3], u[3];
        for (int k = 0; k < 3; k++)
            d[k] = win[k][i] - c[k];
        float len = sqrtf(norm2(d[0], d[1], d[2]));
        for (int k = 0; k < 3; k++)
            u[k] = d[k] / len;

        int bin = (u[0] < 0.0f ? 1 : 0) + (u[1] < 0.0f ? 2 : 0) + (u[2] < 0.0f ? 4 : 0);
        for (int k = 0; k < 3; k++) {
            if (u[k] < -POLE_COS)
                bin = 8 + 2 * k;
            /* later rules override earlier ones */
            if (u[k] > POLE_COS)
                bin = 9 + 2 * k;
        }
        hist[bin] += 1.0f;
    }

    float top = hist[0];
    for (int i = 1; i < ORIENT_BINS; i++)
        if (!(top >= hist[i]))
            top = hist[i];

    uint16_t n = 0;
    float floor_count = top * BIN_FRACTION;
    for (int i = 0; i < ORIENT_BINS; i++)
        if (hist[i] - floor_count > 0.0f)
            n++;
    return n;
}

/* --------------------------------------------------------------- one window */

typedef struct {
    /* previous solution checked against the new window */
    float old_offset[3];
    float old_radius;
    float old_residual;
    uint16_t old_coverage;        /* bins seen from the previous offset */
    /* previous offset, radius re-estimated on this window */
    float kept_offset[3];
    float kept_radius;
    float kept_residual;
    /* full fit */
    sphere_fit fit;
    uint16_t fit_coverage;
} window_report;

static void analyse_window(const talkman_mag_state *s,
                           float win[3][TMC_WINDOW], window_report *rep)
{
    float len[TMC_WINDOW];
    bool have_prev = s->out_residual < INFINITY;

    memset(rep, 0, sizeof *rep);
    rep->old_coverage = coverage(win, s->out_offset);

    if (have_prev) {
        memcpy(rep->old_offset, s->out_offset, sizeof rep->old_offset);
        rep->old_radius = s->out_radius;
        for (int i = 0; i < TMC_WINDOW; i++)
            len[i] = sqrtf(norm2(win[0][i] - s->out_offset[0],
                                 win[1][i] - s->out_offset[1],
                                 win[2][i] - s->out_offset[2]));
        rep->old_residual = rms_about(len, s->out_radius) / s->out_radius;
    } else {
        rep->old_radius = 0.0f;
        rep->old_residual = INFINITY;
    }

    rep->kept_radius = -1.0f;
    rep->kept_residual = INFINITY;

    /* Estimation needs a filled window, and a reason when already good. */
    bool full = win[0][0] != FLT_MAX && win[1][0] != FLT_MAX && win[2][0] != FLT_MAX;
    bool wanted = (float)s->out_margin >= GOOD_MARGIN || !have_prev ||
                  !(rep->old_residual < (REFIT_GROWTH + 1.0f) * s->out_residual);

    if (full && wanted) {
        if (have_prev) {
            rep->kept_radius = mean_of(len);
            rep->kept_residual = rms_about(len, rep->kept_radius) / rep->kept_radius;
            memcpy(rep->kept_offset, s->out_offset, sizeof rep->kept_offset);
        }
        fit_sphere(win, s->out_offset, s->out_residual, &rep->fit);
    } else {
        fit_none(&rep->fit, -1);
    }
    rep->fit_coverage = coverage(win, rep->fit.offset);
}

/* ----------------------------------------------------------------- decision */

static uint16_t quality_class(float residual, uint16_t bins, const uint16_t need[3])
{
    if (residual < 0.0f)
        return MARGIN_POOR;
    if (residual <= RESIDUAL_CLASS_A && bins >= need[0])
        return MARGIN_CLASS_A;
    if (residual <= RESIDUAL_CLASS_B && bins >= need[1])
        return MARGIN_CLASS_B;
    if (residual <= RESIDUAL_CLASS_C && bins >= need[2])
        return MARGIN_CLASS_C;
    return MARGIN_POOR;
}

/* Ranking value of a candidate, lower is better; infinite if unusable. */
static float candidate_score(float radius, float residual, uint16_t bins,
                             const uint16_t need[3])
{
    if (residual < 0.0f)
        return INFINITY;
    if (quality_class(residual, bins, need) > MARGIN_CLASS_C ||
        radius > RADIUS_MAX || radius < RADIUS_MIN || bins < need[2])
        return INFINITY;
    return (float)BINS_REFERENCE / (float)bins + residual / RESIDUAL_CLASS_B;
}

static void take_fit(talkman_mag_state *s, const window_report *r)
{
    memcpy(s->sol_offset, r->fit.offset, sizeof s->sol_offset);
    s->sol_radius = r->fit.radius;
    s->sol_residual = r->fit.residual;
    s->sol_coverage = r->fit_coverage;
}

static void publish_solution(talkman_mag_state *s, uint16_t margin)
{
    memcpy(s->out_offset, s->sol_offset, sizeof s->out_offset);
    s->out_radius = s->sol_radius;
    s->out_residual = s->sol_residual;
    s->out_score = s->sol_score;
    s->out_coverage = s->sol_coverage;
    s->out_margin = margin;
}

/* First estimate after init: adopt stored data or the first successful fit. */
static void first_decision(talkman_mag_state *s, const window_report *r)
{
    const talkman_mag_saved *c = &s->saved_in;

    if (s->have_saved && (uint16_t)c->error_margin < LOAD_MARGIN_LIMIT) {
        s->sol_margin_floor = (uint16_t)c->error_margin;
        s->sol_offset[0] = fixed_to_float(c->offset_x);
        s->sol_offset[1] = fixed_to_float(c->offset_y);
        s->sol_offset[2] = fixed_to_float(c->offset_z);
        s->sol_radius = fixed_to_float(c->radius);
        s->sol_residual = fixed_to_float(c->residual);
        s->sol_coverage = (uint16_t)c->coverage;
        s->sol_score = fixed_to_float(c->score);
        s->sol_margin = (uint16_t)c->error_margin;
    } else if (r->fit.status == 1) {
        s->sol_margin_floor = MARGIN_POOR;
        take_fit(s, r);
        s->sol_score = candidate_score(r->fit.radius, r->fit.residual,
                                       r->fit_coverage, bins_for_new_fit);
        s->sol_margin = MARGIN_POOR;
    } else {
        memset(s->out_offset, 0, sizeof s->out_offset);
        s->out_radius = 0.0f;
        s->out_residual = INFINITY;
        s->out_score = INFINITY;
        s->out_coverage = 0;
        s->out_margin = MARGIN_NONE;
        return;
    }
    s->have_solution = true;
    s->reject_count = 0;
    /* the very first publication carries no coverage, score or margin yet */
    publish_solution(s, MARGIN_NONE);
    s->out_coverage = 0;
    s->out_score = INFINITY;
}

/* returns the margin to report before clamping */
static uint16_t decide(talkman_mag_state *s, const window_report *r)
{
    uint16_t report = MARGIN_NONE;

    if (r->fit.status == 0)
        return report;

    if (r->fit.status == -1) {
        /* nothing new was fitted: only re-grade the current solution */
        uint16_t c = quality_class(r->old_residual, r->old_coverage, bins_for_new_fit);
        if (c <= s->sol_margin && !((float)c > GOOD_MARGIN)) {
            s->sol_margin_floor = c;
            memcpy(s->sol_offset, r->old_offset, sizeof s->sol_offset);
            s->sol_radius = r->old_radius;
            s->sol_residual = r->old_residual;
            s->sol_coverage = r->old_coverage;
            s->sol_margin = c;
        }
        return report;
    }

    float fit_score = candidate_score(r->fit.radius, r->fit.residual,
                                      r->fit_coverage, bins_for_new_fit);
    uint16_t fit_class = quality_class(r->fit.residual, r->fit_coverage, bins_for_new_fit);

    /* Is the current, accurate solution still consistent with the data? */
    if (!((float)s->sol_margin > GOOD_MARGIN) && !(r->old_residual < 0.0f)) {
        float limit = KEEP_RESIDUAL;
        if (r->old_coverage < KEEP_MIN_BINS)
            limit = (float)(KEEP_MIN_BINS - r->old_coverage + 1) * KEEP_RESIDUAL_STEP;
        if (r->old_residual <= limit) {
            /* yes: replace it only by a strictly better fit */
            s->reject_count = 0;
            if (fit_class <= s->sol_margin && !((float)fit_class > GOOD_MARGIN) &&
                fit_score < s->sol_score) {
                s->sol_margin_floor = fit_class;
                take_fit(s, r);
                s->sol_score = fit_score;
                s->sol_margin = fit_class;
            }
            return report;
        }
    }

    /* no: the environment changed or the solution was never good */
    float kept_score = INFINITY;
    if (r->kept_radius > 0.0f && r->kept_residual < INFINITY)
        kept_score = candidate_score(r->kept_radius, r->kept_residual,
                                     r->old_coverage, bins_for_old_offset);

    /* the bar rises slowly while nothing is accepted */
    float age = (float)s->reject_count / (float)REJECT_PATIENCE;
    float bar = (age + 1.0f) * s->sol_score;

    if (fit_score < bar && !((float)fit_class > 15.0f)) {
        s->reject_count = 0;
        s->sol_margin_floor = fit_class;
        take_fit(s, r);
        s->sol_score = fit_score;
        s->sol_margin = fit_class;
        return report;
    }
    if (kept_score < bar) {
        uint16_t c = quality_class(r->kept_residual, r->old_coverage, bins_for_old_offset);
        if (!((float)c > 15.0f)) {
            s->reject_count = 0;
            if (c >= s->sol_margin_floor)
                s->sol_margin_floor = c;
            memcpy(s->sol_offset, r->kept_offset, sizeof s->sol_offset);
            s->sol_radius = r->kept_radius;
            s->sol_residual = r->kept_residual;
            s->sol_coverage = r->old_coverage;
            s->sol_score = kept_score;
            s->sol_margin = c;
            return report;
        }
    }

    uint32_t n = (uint32_t)s->reject_count + 1u;
    if (n > 0xffff)
        n = 0xffff;
    s->reject_count = (uint16_t)n;
    if (s->reject_count > REJECT_PATIENCE) {
        s->sol_margin = MARGIN_NONE;
    } else {
        uint16_t c = quality_class(r->old_residual, r->old_coverage, bins_for_new_fit);
        if (c > MARGIN_CLASS_C)
            c = MARGIN_CLASS_C;
        report = (uint16_t)(c + 1);
    }
    return report;
}

static void estimate(talkman_mag_state *s)
{
    float win[3][TMC_WINDOW];
    window_report rep;

    s->fill -= TMC_HOP;
    if (s->fill < TMC_WINDOW - TMC_HOP) {
        s->read_pos += s->fill - (TMC_WINDOW - TMC_HOP);
        if (s->read_pos < 0)
            s->read_pos += TMC_RING;
        s->fill = TMC_WINDOW - TMC_HOP;
    }
    int start = s->read_pos - (TMC_WINDOW - TMC_HOP);
    if (start < 0)
        start += TMC_RING;
    for (int k = 0; k < 3; k++) {
        int j = start;
        for (int i = 0; i < TMC_WINDOW; i++) {
            win[k][i] = s->ring[k][j];
            if (++j == TMC_RING)
                j = 0;
        }
    }
    s->read_pos = (start + TMC_WINDOW) % TMC_RING;

    analyse_window(s, win, &rep);

    if (!s->have_solution) {
        first_decision(s, &rep);
        return;
    }

    uint16_t report = decide(s, &rep);
    if (s->reject_count == 0 || report <= s->sol_margin)
        report = s->sol_margin;
    if (report < s->sol_margin_floor)
        report = s->sol_margin_floor;
    publish_solution(s, report);
}

/* One algorithm step: store the sample, estimate on every 64th step. */
static void step(talkman_mag_state *s, const float v[3])
{
    int w = s->write_pos;
    for (int k = 0; k < 3; k++)
        s->ring[k][w] = v[k];
    if (++w >= TMC_RING)
        w -= TMC_RING;
    s->write_pos = w;

    s->fill++;
    if (s->fill > TMC_RING) {
        s->read_pos += s->fill - TMC_RING;
        if (s->read_pos > TMC_RING)
            s->read_pos -= TMC_RING;
    }

    if (s->step_counter == 0)
        estimate(s);
    s->step_counter++;
    if (s->step_counter >= TMC_HOP)
        s->step_counter = 0;
    s->stepped = true;
}

/* --------------------------------------------------------------- public API */

void talkman_mag_init(talkman_mag_state *s, const talkman_mag_saved *saved)
{
    memset(s, 0, sizeof *s);
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < TMC_RING; i++)
            s->ring[k][i] = FLT_MAX;
    s->write_pos = TMC_WINDOW;
    s->fill = TMC_WINDOW;
    s->read_pos = TMC_WINDOW - TMC_HOP;
    s->out_residual = INFINITY;
    if (saved != NULL) {
        s->have_saved = true;
        s->saved_in = *saved;
        s->stored_offset[0] = fixed_to_float(saved->offset_x);
        s->stored_offset[1] = fixed_to_float(saved->offset_y);
        s->stored_offset[2] = fixed_to_float(saved->offset_z);
    }
}

void talkman_mag_set_matrix(talkman_mag_state *s, const int32_t e[9])
{
    s->matrix_enabled = e != NULL;
    if (e != NULL)
        for (int i = 0; i < 9; i++)
            s->matrix[i] = fixed_to_float(e[i]);
}

int talkman_mag_set_interval_ms(talkman_mag_state *s, uint32_t interval_ms)
{
    if (interval_ms == 0)
        return -1;
    s->interval_ms = interval_ms;
    if (interval_ms <= TMC_STEP_MS) {
        s->steps_per_sample = 1;
        s->samples_per_step = TMC_STEP_MS / interval_ms;
    } else {
        s->steps_per_sample = interval_ms / TMC_STEP_MS;
        /* absurd intervals must not turn into an endless loop */
        if (s->steps_per_sample > 4096)
            s->steps_per_sample = 4096;
        s->samples_per_step = 1;
    }
    s->sample_counter = s->samples_per_step - 1;
    return 0;
}

/* Timestamp driven mode (not part of the original): one step per 25 ms of
 * elapsed time, sample and hold, at most one second of catching up. */
static uint32_t steps_from_time(talkman_mag_state *s, int64_t ts)
{
    const int64_t period = (int64_t)TMC_STEP_MS * 1000000;
    const int64_t limit = 40 * period;

    if (!s->have_timestamp || ts < s->last_timestamp_ns) {
        s->have_timestamp = true;
        s->last_timestamp_ns = ts;
        s->time_credit_ns = 0;
        return 1;
    }
    uint64_t dt = (uint64_t)ts - (uint64_t)s->last_timestamp_ns;
    s->last_timestamp_ns = ts;
    s->time_credit_ns += dt > (uint64_t)limit ? limit : (int64_t)dt;
    uint32_t n = 0;
    while (s->time_credit_ns >= period && n < 40) {
        s->time_credit_ns -= period;
        n++;
    }
    return n;
}

void talkman_mag_process(talkman_mag_state *s, const float raw[3],
                         int64_t timestamp_ns, talkman_mag_output *out)
{
    float corrected[3];
    bool usable = true;
    int steps = 0;

    if (s->matrix_enabled) {
        const float *m = s->matrix;
        for (int k = 0; k < 3; k++) {
            float t = m[3 * k] * raw[0];
            t += m[3 * k + 1] * raw[1];
            t += m[3 * k + 2] * raw[2];
            corrected[k] = t;
        }
    } else {
        memcpy(corrected, raw, sizeof corrected);
    }

    /* The original only ever sees values converted from int32, so refusing
     * NaN, infinity and huge values changes nothing for real sensor data. */
    for (int k = 0; k < 3; k++)
        if (!(fabsf(raw[k]) <= INPUT_LIMIT) || !isfinite(corrected[k]))
            usable = false;

    if (usable) {
        if (s->interval_ms != 0) {
            for (uint32_t i = 0; i < s->steps_per_sample; i++) {
                if (++s->sample_counter >= s->samples_per_step) {
                    step(s, corrected);
                    s->sample_counter = 0;
                    steps++;
                }
            }
        } else {
            for (uint32_t n = steps_from_time(s, timestamp_ns); n != 0; n--) {
                step(s, corrected);
                steps++;
            }
        }
    }

    for (int k = 0; k < 3; k++) {
        out->raw[k] = raw[k];
        out->corrected[k] = corrected[k];
        out->offset[k] = s->out_offset[k];
        out->field[k] = corrected[k] - s->out_offset[k];
    }
    out->error_margin = (float)s->out_margin;
    out->accuracy = s->out_margin <= 10 ? 3 : s->out_margin <= 20 ? 2 : 1;
    /* before the first step nothing is known */
    if (!s->stepped)
        out->accuracy = 1;
    out->radius = s->out_radius;
    out->residual = s->out_residual;
    out->score = s->out_score;
    out->coverage = s->out_coverage;
    out->steps = steps;
    out->sample_rejected = !usable;
}

bool talkman_mag_save(talkman_mag_state *s, talkman_mag_saved *out)
{
    /* without a single step the offsets are still zero and would overwrite a
     * good stored calibration */
    if (!s->stepped)
        return false;
    if (s->out_offset[0] == s->stored_offset[0] &&
        s->out_offset[1] == s->stored_offset[1] &&
        s->out_offset[2] == s->stored_offset[2])
        return false;
    out->offset_x = float_to_fixed(s->out_offset[0]);
    out->offset_y = float_to_fixed(s->out_offset[1]);
    out->offset_z = float_to_fixed(s->out_offset[2]);
    out->radius = float_to_fixed(s->out_radius);
    out->residual = float_to_fixed(s->out_residual);
    out->score = float_to_fixed(s->out_score);
    out->coverage = s->out_coverage;
    out->error_margin = s->out_margin;
    memcpy(s->stored_offset, s->out_offset, sizeof s->stored_offset);
    return true;
}

void talkman_mag_from_sensor_q16(const int32_t sensor[3], float raw[3])
{
    static const int source[3] = {1, 0, 2};
    for (int k = 0; k < 3; k++) {
        float gauss = (float)sensor[source[k]] / 65536.0f;
        raw[k] = gauss * 100.0f;
    }
    raw[2] = -1.0f * raw[2];
}
