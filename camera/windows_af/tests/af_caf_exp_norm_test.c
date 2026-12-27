/* Host tests for af_caf_exp_norm.h (Problem C: persist.camera.talkman.cafexpnorm).
 * Compiles the real production header used by original_af_worker.c and verifies:
 *  - failing uncompensated case: +50% AE exposure step causes mean RGB shift > 0.30
 *  - compensated case: same +50% AE step reduces normalized RGB shift to ~0
 *  - pipeline lag tolerance: AE steps 2 frames before sensor applies it -> zero false dip
 *  - real lighting change with steady AE is preserved (not cancelled)
 *  - real spatial scene motion at changed exposure is preserved
 *  - missing AE snapshot hold, +-2 EV scale clamp, domain extraction, reset, property gate. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../af_caf_exp_norm.h"

static void fill_scene(uint8_t planes[3][AF_CAF_EXP_NORM_CELLS], float gain, int variant)
{
    for (unsigned y = 0; y < 48u; ++y) {
        for (unsigned x = 0; x < 64u; ++x) {
            unsigned i = y * 64u + x;
            float base_r, base_g, base_b;
            if (variant == 0) {
                /* Monitor-like bright rectangle in center on darker background. */
                int inside = (x >= 16u && x < 48u && y >= 12u && y < 36u);
                base_r = inside ? 110.0f : 35.0f;
                base_g = inside ? 115.0f : 38.0f;
                base_b = inside ? 120.0f : 42.0f;
            } else {
                /* Shifted / different object (real motion). */
                int inside = (x >= 32u && x < 60u && y >= 20u && y < 44u);
                base_r = inside ? 140.0f : 25.0f;
                base_g = inside ? 70.0f  : 55.0f;
                base_b = inside ? 45.0f  : 90.0f;
            }
            float vals[3] = {base_r * gain, base_g * gain, base_b * gain};
            for (unsigned c = 0; c < 3u; ++c) {
                float v = vals[c] + 0.5f;
                planes[c][i] = v >= 255.0f ? 255u : (v <= 0.0f ? 0u : (uint8_t)v);
            }
        }
    }
}

/* Mean relative per-cell RGB difference between two frames (mirrors rgbMotion > 0.3 check). */
static double mean_rel_diff(const uint8_t a[3][AF_CAF_EXP_NORM_CELLS],
                            const uint8_t b[3][AF_CAF_EXP_NORM_CELLS])
{
    double sum = 0.0;
    for (unsigned c = 0; c < 3u; ++c) {
        for (unsigned i = 0; i < AF_CAF_EXP_NORM_CELLS; ++i) {
            double ref = a[c][i] > 1 ? (double)a[c][i] : 1.0;
            sum += fabs((double)b[c][i] - (double)a[c][i]) / ref;
        }
    }
    return sum / (3.0 * (double)AF_CAF_EXP_NORM_CELLS);
}

static void test_failing_and_compensated_ae_step(void)
{
    uint8_t raw0[3][AF_CAF_EXP_NORM_CELLS];
    uint8_t raw_step[3][AF_CAF_EXP_NORM_CELLS];
    fill_scene(raw0, 1.0f, 0);
    fill_scene(raw_step, 1.5f, 0); /* static monitor, AE raised exposure +50% */

    /* Failing uncompensated case: raw brightness shift exceeds 0.30 threshold! */
    const double raw_diff = mean_rel_diff(raw0, raw_step);
    assert(raw_diff > 0.45);

    /* Compensated case with 2-frame sensor/ISP exposure pipeline lag. */
    struct af_caf_exp_norm st;
    af_caf_exp_norm_reset(&st);
    const uint8_t *src0[3] = {raw0[0], raw0[1], raw0[2]};
    const uint8_t *src_step[3] = {raw_step[0], raw_step[1], raw_step[2]};
    struct af_caf_exp_norm_info info;

    /* Frame 0: baseline at 10,000 us*x. */
    uint8_t base_norm[3][AF_CAF_EXP_NORM_CELLS];
    assert(af_caf_exp_norm_apply(&st, src0, AF_CAF_EXP_NORM_CELLS, 10000u, 1u, &info));
    assert(info.scale == 1.0f);
    memcpy(base_norm, st.planes, sizeof(base_norm));

    /* Frame 1 & 2: AE already commands 15,000 us*x, but sensor BG still shows 10,000 us*x (lag!). */
    for (int lag = 0; lag < 2; ++lag) {
        assert(af_caf_exp_norm_apply(&st, src0, AF_CAF_EXP_NORM_CELLS, 15000u, 1u, &info));
        double d = mean_rel_diff(base_norm, st.planes);
        assert(d < 0.02); /* ZERO false dip during AE pipeline latency! */
    }

    /* Frame 3..8: new 15,000 us*x exposure lands on sensor -> raw pixels jump +50%,
     * normalized planes must stay virtually identical to frame 0! */
    for (int f = 0; f < 6; ++f) {
        assert(af_caf_exp_norm_apply(&st, src_step, AF_CAF_EXP_NORM_CELLS, 15000u, 1u, &info));
        double d = mean_rel_diff(base_norm, st.planes);
        assert(d < 0.02); /* compensated: well below 0.30! */
    }
    printf("ae_step_and_lag: raw_diff=%.3f compensated_diff=%.4f PASS\n",
           raw_diff, mean_rel_diff(base_norm, st.planes));
}

static void test_preserves_real_scene_and_lighting_changes(void)
{
    uint8_t raw0[3][AF_CAF_EXP_NORM_CELLS];
    uint8_t raw_dim[3][AF_CAF_EXP_NORM_CELLS];
    uint8_t raw_moved[3][AF_CAF_EXP_NORM_CELLS];
    fill_scene(raw0, 1.0f, 0);
    fill_scene(raw_dim, 0.5f, 0);   /* real 50% room dimming while AE stays steady */
    fill_scene(raw_moved, 1.4f, 1); /* real pan/object motion + AE change */

    struct af_caf_exp_norm st;
    af_caf_exp_norm_reset(&st);
    const uint8_t *src0[3] = {raw0[0], raw0[1], raw0[2]};
    const uint8_t *src_dim[3] = {raw_dim[0], raw_dim[1], raw_dim[2]};
    const uint8_t *src_moved[3] = {raw_moved[0], raw_moved[1], raw_moved[2]};
    struct af_caf_exp_norm_info info;

    /* Establish steady AE at 10,000 us*x across the full 4-frame lag window. */
    uint8_t base_norm[3][AF_CAF_EXP_NORM_CELLS];
    for (int f = 0; f < 4; ++f) {
        assert(af_caf_exp_norm_apply(&st, src0, AF_CAF_EXP_NORM_CELLS, 10000u, 1u, &info));
    }
    memcpy(base_norm, st.planes, sizeof(base_norm));

    /* Real lighting change with steady AE must NOT be erased! */
    assert(af_caf_exp_norm_apply(&st, src_dim, AF_CAF_EXP_NORM_CELLS, 10000u, 1u, &info));
    assert(fabsf(info.scale - 1.0f) < 1e-5f);
    double dim_diff = mean_rel_diff(base_norm, st.planes);
    assert(dim_diff > 0.45);

    /* Real spatial motion (even combined with AE step) must STILL produce large RGB diff! */
    assert(af_caf_exp_norm_apply(&st, src_moved, AF_CAF_EXP_NORM_CELLS, 14000u, 1u, &info));
    double move_diff = mean_rel_diff(base_norm, st.planes);
    assert(move_diff > 0.35);

    printf("real_changes_preserved: dim_diff=%.3f move_diff=%.3f PASS\n", dim_diff, move_diff);
}

static void test_edge_cases_and_helpers(void)
{
    assert(!af_caf_exp_norm_prop_enabled(0, '\0'));
    assert(!af_caf_exp_norm_prop_enabled(1, '0'));
    assert(!af_caf_exp_norm_prop_enabled(2, '1'));
    assert(af_caf_exp_norm_prop_enabled(1, '1'));

    unsigned domain = 99u;
    assert(af_caf_exp_norm_extract(64u | 4u, 25000u, 10000u, 512u, &domain) == 25000u && domain == 1u);
    assert(af_caf_exp_norm_extract(4u, 0u, 10000u, 512u, &domain) == 20000u && domain == 2u);
    assert(af_caf_exp_norm_extract(4u, 0u, 10000u, 0u, &domain) == 0u && domain == 0u);
    assert(af_caf_exp_norm_extract(0u, 0u, 0u, 0u, &domain) == 0u && domain == 0u);

    uint8_t raw[3][AF_CAF_EXP_NORM_CELLS];
    fill_scene(raw, 1.0f, 0);
    const uint8_t *src[3] = {raw[0], raw[1], raw[2]};
    struct af_caf_exp_norm st;
    struct af_caf_exp_norm_info info;
    af_caf_exp_norm_reset(&st);

    /* Clamp extreme exposure ratio (+10x -> clamped to 0.25x, 0.1x -> clamped to 4.0x). */
    assert(af_caf_exp_norm_apply(&st, src, AF_CAF_EXP_NORM_CELLS, 10000u, 1u, &info));
    for (int f = 0; f < 4; ++f)
        assert(af_caf_exp_norm_apply(&st, src, AF_CAF_EXP_NORM_CELLS, 100000u, 1u, &info));
    assert(fabsf(info.scale - AF_CAF_EXP_NORM_MIN_SCALE) < 1e-5f);

    /* Transient missing AE snapshot holds last_scale for up to 5 frames, then falls back to 1.0. */
    for (unsigned m = 0; m < AF_CAF_EXP_NORM_MISSING_HOLD; ++m) {
        assert(af_caf_exp_norm_apply(&st, src, AF_CAF_EXP_NORM_CELLS, 0u, 0u, &info));
        assert(fabsf(info.scale - AF_CAF_EXP_NORM_MIN_SCALE) < 1e-5f);
    }
    assert(af_caf_exp_norm_apply(&st, src, AF_CAF_EXP_NORM_CELLS, 0u, 0u, &info));
    assert(fabsf(info.scale - 1.0f) < 1e-5f);

    /* Reject invalid inputs cleanly. */
    assert(!af_caf_exp_norm_apply(NULL, src, AF_CAF_EXP_NORM_CELLS, 10000u, 1u, &info));
    assert(!af_caf_exp_norm_apply(&st, src, 0u, 10000u, 1u, &info));
    assert(!af_caf_exp_norm_apply(&st, src, AF_CAF_EXP_NORM_CELLS + 1u, 10000u, 1u, &info));

    printf("edge_cases: PASS\n");
}

int main(void)
{
    test_failing_and_compensated_ae_step();
    test_preserves_real_scene_and_lighting_changes();
    test_edge_cases_and_helpers();
    puts("PASS af_caf_exp_norm");
    return 0;
}
