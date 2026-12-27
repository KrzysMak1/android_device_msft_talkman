/* Host tests for rear_flash_win.h (Problem A: persist.vendor.camera.talkman.re16.rearflashwin).
 * Compiles the real production header used by aec_live.c and exercises:
 *  - failing baseline (switch off routes AUTO/ON light preview to native 6; naive no-hysteresis flips)
 *  - exhaustive bit-for-bit identity with legacy route logic when switch is off
 *  - scripted frame sequences: AUTO light, dark, precapture, flash, return, tap AF,
 *    ON mode, TORCH, mode changes, AE lock, hysteresis, exposure continuity, stream restart. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../rear_flash_win.h"

/* IMX230 real rear 30 fps timing parameters (from physical_timing.h). */
static const uint32_t kLL = 6024u;
static const uint32_t kVT = 600000000u;
static const uint32_t kMaxLines = 65515u;
static const float kMaxGain = 126.78125f;

static double prod_of(uint32_t lines, float gain)
{
    return (double)lines * (double)kLL * 1000000.0 * (double)gain / (double)kVT;
}

static uint32_t lines_for_us(uint32_t us)
{
    return (uint32_t)(((uint64_t)us * kVT + (uint64_t)kLL * 500000u) /
                      ((uint64_t)kLL * 1000000u));
}

static struct talkman_rear_flash_input base_input(uint64_t now_us)
{
    struct talkman_rear_flash_input in;
    memset(&in, 0, sizeof(in));
    in.now_us = now_us;
    in.reply_received_us = now_us - 15000u;
    in.profile = 0u;
    in.selected = 2;
    in.active = 1;
    in.manual = 0;
    in.locked = 0;
    in.has_reply = 1;
    in.flash_native_prop = 1;
    in.led_mode = 1u; /* AUTO */
    in.native_product = 20000.0;
    in.windows_product = 20000.0;
    return in;
}

/* Simulates one SOF applying route + slew just as aec_live.c does. */
static unsigned run_sof(struct talkman_rear_flash_win *st,
                        const struct talkman_rear_flash_input *in,
                        uint32_t *nat_lines, float *nat_gain, uint32_t *nat_iso,
                        uint32_t *win_lines, float *win_gain, uint32_t *win_iso,
                        double *applied_product_out)
{
    unsigned slew = 0u;
    unsigned route = talkman_aec_select_route(st, in, &slew);
    double applied = 0.0;

    if (route) {
        uint32_t l = *nat_lines;
        float g = *nat_gain;
        uint32_t iso = *nat_iso;
        applied = prod_of(l, g);
        if (st->enabled && slew && !in->locked) {
            double target = talkman_rear_flash_slew_step(st, applied);
            if (target != applied &&
                talkman_rear_flash_adjust_exposure(target, kLL, kVT, kMaxLines, kMaxGain, &l, &g, &iso)) {
                *nat_lines = l;
                *nat_gain = g;
                *nat_iso = iso;
                applied = prod_of(l, g);
            }
        }
    } else {
        uint32_t l = *win_lines;
        float g = *win_gain;
        uint32_t iso = *win_iso;
        applied = prod_of(l, g);
        if (st->enabled && slew && !in->locked) {
            double target = talkman_rear_flash_slew_step(st, applied);
            if (target != applied &&
                talkman_rear_flash_adjust_exposure(target, kLL, kVT, kMaxLines, kMaxGain, &l, &g, &iso)) {
                *win_lines = l;
                *win_gain = g;
                *win_iso = iso;
                applied = prod_of(l, g);
            }
        }
    }
    if (st->enabled)
        talkman_rear_flash_note_applied(st, applied);
    if (applied_product_out)
        *applied_product_out = applied;
    return route;
}

/* 1. Failing baseline: switch off forces AUTO/ON light preview onto native route 6. */
static void test_failing_baseline_and_off_identity(void)
{
    assert(!talkman_rear_flash_win_enabled(0, '\0'));
    assert(!talkman_rear_flash_win_enabled(1, '0'));
    assert(!talkman_rear_flash_win_enabled(2, '1'));
    assert(talkman_rear_flash_win_enabled(1, '1'));

    struct talkman_rear_flash_win off_st;
    talkman_rear_flash_win_reset(&off_st, 0u);

    /* Reproduce Problem A when switch is off: bright AUTO/ON preview -> route 6 (native). */
    struct talkman_rear_flash_input bright = base_input(1000000u);
    bright.led_mode = 1u;
    assert(talkman_aec_select_route(&off_st, &bright, NULL) == 6u);
    bright.led_mode = 2u;
    assert(talkman_aec_select_route(&off_st, &bright, NULL) == 6u);

    /* Exhaustive identity check against the exact legacy aec_live.c formula when off. */
    unsigned cases = 0u;
    for (unsigned profile = 0; profile < 2; ++profile)
     for (int selected = 0; selected <= 2; ++selected)
      for (int active = 0; active < 2; ++active)
       for (int manual = 0; manual < 2; ++manual)
        for (int has_reply = 0; has_reply < 2; ++has_reply)
         for (int fnp = 0; fnp < 2; ++fnp)
          for (uint32_t lm = 0; lm <= 3; ++lm)
           for (unsigned bits = 0; bits < 64u; ++bits) {
            struct talkman_rear_flash_input in = base_input(2000000u);
            in.profile = profile;
            in.selected = selected;
            in.active = active;
            in.manual = manual;
            in.has_reply = has_reply;
            in.flash_native_prop = fnp;
            in.led_mode = lm;
            in.out60 = (bits >> 0) & 1u;
            in.out68 = (bits >> 1) & 1u;
            in.out90 = (bits >> 2) & 1u;
            in.preflash = (bits >> 3) & 1u;
            in.focus_led = (bits >> 4) & 1u;
            in.strobe = (bits >> 5) & 1u;

            const int legacy_flash = in.out60 || in.out68 || in.out90 ||
                                     in.preflash || in.focus_led || in.strobe;
            const int legacy_native = (profile == 0u) && (lm == 1u || lm == 2u) && fnp;
            const unsigned expected = selected != 2 ? 1u :
                                      !active       ? 2u :
                                      manual        ? 3u :
                                      legacy_native ? 6u :
                                      legacy_flash  ? 4u :
                                      !has_reply    ? 5u : 0u;
            unsigned slew = 99u;
            const unsigned got = talkman_aec_select_route(&off_st, &in, &slew);
            assert(got == expected);
            assert(slew == 0u);
            ++cases;
           }
    printf("off_identity: %u cases PASS\n", cases);
}

/* 2. Scripted sequence: AUTO light -> dark -> precapture -> preflash -> strobe -> settle -> light. */
static void test_auto_light_dark_precapture_flash_return(void)
{
    struct talkman_rear_flash_win st;
    talkman_rear_flash_win_reset(&st, 1u);

    uint64_t t = 1000000u;
    const uint64_t dt = 33333u; /* 30 fps */
    double prev_applied = 0.0;
    unsigned prev_route = 0u;

    /* Phase 1: AUTO preview in bright light (10 ms @ 1.5x = 15,000 us*x).
     * Even with a single-frame out90=1 open-loop glitch, stays on Windows route 0. */
    for (unsigned f = 0; f < 10; ++f, t += dt) {
        struct talkman_rear_flash_input in = base_input(t);
        in.led_mode = 1u;
        in.out90 = (f == 4 || f == 7) ? 1u : 0u; /* transient open-loop glitches */
        uint32_t nl = lines_for_us(12000), wl = lines_for_us(10000);
        float ng = 1.5f, wg = 1.5f;
        uint32_t niso = 75u, wiso = 75u;
        in.native_product = prod_of(nl, ng);
        in.windows_product = prod_of(wl, wg);

        double applied = 0.0;
        unsigned route = run_sof(&st, &in, &nl, &ng, &niso, &wl, &wg, &wiso, &applied);
        assert(route == 0u); /* Windows drives preview */
        assert(wl == lines_for_us(10000)); /* antibanding grid preserved */
        prev_applied = applied;
        prev_route = route;
    }

    /* Phase 2: Scene darkens -> Windows ramps to 30 ms @ 6x = 180,000 us*x (>= 160k enter),
     * while native AE was lagging/drifted at 360,000 us*x (2x jump if unslewed!).
     * Must hand over on the 4th dark frame AND slew smoothly <= 1.12x per SOF! */
    for (unsigned f = 0; f < 12; ++f, t += dt) {
        struct talkman_rear_flash_input in = base_input(t);
        in.led_mode = 1u;
        in.out90 = (f >= 6) ? 1u : 0u; /* native settles in closed loop and asserts flash_needed */
        uint32_t nl = lines_for_us(30000), wl = lines_for_us(30000);
        float ng = 12.0f, wg = 6.0f; /* 360k vs 180k */
        uint32_t niso = 600u, wiso = 300u;
        in.native_product = prod_of(nl, ng);
        in.windows_product = prod_of(wl, wg);

        double applied = 0.0;
        unsigned route = run_sof(&st, &in, &nl, &ng, &niso, &wl, &wg, &wiso, &applied);
        if (f < 3) {
            assert(route == 0u);
        } else {
            assert(route == 4u); /* handed over early on 4th dark frame */
            /* Continuity check: step ratio from previous SOF must be <= 1.125 (1.12 + rounding). */
            double ratio = applied / prev_applied;
            assert(ratio >= 1.0 / 1.125 && ratio <= 1.125);
        }
        prev_applied = applied;
        prev_route = route;
    }

    /* Phase 3: Precapture trigger -> pre-flash (out60=1, preflash=1, out68=1) -> main strobe (strobe=1).
     * Native flash exposure MUST be passed through 100% untouched (no slew clamp!). */
    for (unsigned f = 0; f < 8; ++f, t += dt) {
        struct talkman_rear_flash_input in = base_input(t);
        in.led_mode = 1u;
        in.out90 = 1u;
        in.out60 = (f < 5) ? 1u : 0u;
        in.preflash = (f < 5) ? 1u : 0u;
        in.out68 = 1u;
        in.strobe = (f >= 5) ? 1u : 0u;
        in.fnf_led_flags = (f < 5) ? 1u : 4u;
        uint32_t nl = lines_for_us(8000), wl = lines_for_us(30000);
        float ng = 2.0f, wg = 6.0f; /* sudden bright preflash/strobe exposure */
        uint32_t niso = 100u, wiso = 300u;
        in.native_product = prod_of(nl, ng);
        in.windows_product = prod_of(wl, wg);

        double applied = 0.0;
        unsigned route = run_sof(&st, &in, &nl, &ng, &niso, &wl, &wg, &wiso, &applied);
        assert(route == 4u);
        assert(nl == lines_for_us(8000) && ng == 2.0f && niso == 100u); /* untouched! */
        prev_applied = applied;
        prev_route = route;
    }
    const uint64_t led_end_t = t - dt;

    /* Phase 4: Flash ended, scene returns to light (10 ms @ 2x = 20,000 us*x),
     * native is at 40,000 us*x (2x difference when returning to Windows!).
     * Must wait >= 400 ms dark settle AND post-LED Windows reply AND 12 clear frames,
     * then return to Windows route 0 with smooth slew <= 1.12x per SOF and preserved antibanding lines. */
    unsigned returned_at = 0u;
    for (unsigned f = 0; f < 40; ++f, t += dt) {
        struct talkman_rear_flash_input in = base_input(t);
        in.led_mode = 1u;
        in.out90 = 0u;
        in.reply_received_us = t - 15000u;
        uint32_t nl = lines_for_us(20000), wl = lines_for_us(10000);
        float ng = 2.0f, wg = 2.0f; /* native 40k, windows 20k */
        uint32_t niso = 100u, wiso = 100u;
        in.native_product = prod_of(nl, ng);
        in.windows_product = prod_of(wl, wg);

        double applied = 0.0;
        unsigned route = run_sof(&st, &in, &nl, &ng, &niso, &wl, &wg, &wiso, &applied);
        if (t - led_end_t < TALKMAN_REAR_FLASH_SETTLE_US) {
            assert(route == 4u); /* must NOT return during 400 ms LED dark settle */
        }
        if (route == 0u && !returned_at) {
            returned_at = f;
            /* Check exposure continuity on the return hand-over! */
            double ratio = applied / prev_applied;
            assert(ratio >= 1.0 / 1.125 && ratio <= 1.125);
            /* Antibanding grid (10 ms lines) preserved while gain slews! */
            assert(wl == lines_for_us(10000));
        } else if (returned_at) {
            assert(route == 0u); /* never flips back once settled in light */
            double ratio = applied / prev_applied;
            assert(ratio >= 1.0 / 1.125 && ratio <= 1.125);
        }
        prev_applied = applied;
        prev_route = route;
    }
    assert(returned_at > 0u);
    (void)prev_route;
    printf("auto_sequence: returned smoothly at frame %u PASS\n", returned_at);
}

/* 3. Tap AF (light & dark AF-assist), ON mode, TORCH, mode change, hysteresis, lock, restart. */
static void test_tap_af_modes_hysteresis_restart(void)
{
    struct talkman_rear_flash_win st;
    talkman_rear_flash_win_reset(&st, 1u);
    uint64_t t = 5000000u;
    const uint64_t dt = 33333u;

    /* Start in AUTO light -> Windows route 0. */
    struct talkman_rear_flash_input in = base_input(t);
    assert(talkman_aec_select_route(&st, &in, NULL) == 0u);
    talkman_rear_flash_note_applied(&st, 20000.0);

    /* Tap AF in dark triggers AF-assist LED (focus_led=1 / led_est_af=1): immediate 0-frame hand-over! */
    t += dt;
    in = base_input(t);
    in.focus_led = 1u;
    in.led_est_af = 1u;
    unsigned slew = 99u;
    assert(talkman_aec_select_route(&st, &in, &slew) == 4u);
    assert(slew == 0u); /* never slew active AF-assist LED */

    /* AF-assist ends -> stays native for 400ms settle + 12 clear frames -> returns to Windows. */
    t += 500000u;
    for (unsigned f = 0; f < TALKMAN_REAR_FLASH_EXIT_FRAMES - 1u; ++f, t += dt) {
        in = base_input(t);
        assert(talkman_aec_select_route(&st, &in, NULL) == 4u);
    }
    t += dt;
    in = base_input(t);
    assert(talkman_aec_select_route(&st, &in, &slew) == 0u);
    assert(slew == 1u);

    /* Mode change AUTO -> ON (led_mode=2), where native out90=1 permanently in preview!
     * Must STAY on Windows route 0 until actual precapture/LED starts. */
    for (unsigned f = 0; f < 6; ++f, t += dt) {
        in = base_input(t);
        in.led_mode = 2u;
        in.out90 = 1u;
        assert(talkman_aec_select_route(&st, &in, NULL) == 0u);
    }
    /* ON mode precapture/preflash starts -> immediate native 4, untouched. */
    t += dt;
    in = base_input(t);
    in.led_mode = 2u;
    in.out90 = 1u;
    in.out60 = 1u;
    in.preflash = 1u;
    assert(talkman_aec_select_route(&st, &in, &slew) == 4u);
    assert(slew == 0u);
    /* ON mode flash ends -> after 400ms + 12 clear frames returns to Windows 0 despite out90=1! */
    t += 500000u;
    unsigned on_returned = 0u;
    for (unsigned f = 0; f < 15; ++f, t += dt) {
        in = base_input(t);
        in.led_mode = 2u;
        in.out90 = 1u;
        if (talkman_aec_select_route(&st, &in, NULL) == 0u) {
            on_returned = 1u;
            break;
        }
    }
    assert(on_returned);

    /* Mode change -> TORCH (led_mode=3) -> immediate native 4; back to AUTO -> settles then Windows 0. */
    t += dt;
    in = base_input(t);
    in.led_mode = 3u;
    assert(talkman_aec_select_route(&st, &in, &slew) == 4u);
    assert(slew == 0u);
    t += 500000u;
    unsigned torch_returned = 0u;
    for (unsigned f = 0; f < 15; ++f, t += dt) {
        in = base_input(t);
        in.led_mode = 1u;
        if (talkman_aec_select_route(&st, &in, NULL) == 0u) {
            torch_returned = 1u;
            break;
        }
    }
    assert(torch_returned);

    /* Hysteresis test: oscillating out90 (1,0,1,0...) or product in deadband (135k) NEVER flips! */
    unsigned flips = 0u, last = 0u;
    for (unsigned f = 0; f < 30; ++f, t += dt) {
        in = base_input(t);
        in.led_mode = 1u;
        in.out90 = f & 1u;
        in.windows_product = (f & 1u) ? 150000.0 : 120000.0;
        unsigned r = talkman_aec_select_route(&st, &in, NULL);
        if (r != last) ++flips;
        last = r;
    }
    assert(flips == 0u && last == 0u);

    /* Send one clear frame after the alternating loop, then verify 3 consecutive
     * out90=1 frames hand over to native, AE lock holds native, and OFF returns. */
    t += dt;
    in = base_input(t);
    in.led_mode = 1u;
    in.out90 = 0u;
    assert(talkman_aec_select_route(&st, &in, NULL) == 0u);
    for (unsigned f = 0; f < 3; ++f, t += dt) {
        in = base_input(t);
        in.led_mode = 1u;
        in.out90 = 1u;
        unsigned r = talkman_aec_select_route(&st, &in, NULL);
        assert(r == (f < 2 ? 0u : 4u));
    }
    /* AE lock holds native even if scene brightens. */
    for (unsigned f = 0; f < 20; ++f, t += dt) {
        in = base_input(t);
        in.led_mode = 1u;
        in.locked = 1;
        in.out90 = 0u;
        in.windows_product = 15000.0;
        in.native_product = 15000.0;
        assert(talkman_aec_select_route(&st, &in, NULL) == 4u);
    }
    /* Unlock and switch to flash OFF -> returns to Windows 0 with slew armed. */
    t += dt;
    in = base_input(t);
    in.led_mode = 0u;
    in.locked = 0;
    assert(talkman_aec_select_route(&st, &in, &slew) == 0u);
    assert(slew == 1u);

    /* Stream restart resets all state cleanly. */
    talkman_rear_flash_win_reset(&st, 1u);
    assert(st.enabled == 1u && st.native_route == 0u && st.led_active_us == 0u &&
           st.last_applied_product == 0.0 && st.slew_frames == 0u);
    talkman_rear_flash_win_reset(&st, 0u);
    in = base_input(t);
    in.led_mode = 1u;
    assert(talkman_aec_select_route(&st, &in, NULL) == 6u);

    printf("tap_af_modes_hysteresis_restart: PASS\n");
}

int main(void)
{
    test_failing_baseline_and_off_identity();
    test_auto_light_dark_precapture_flash_return();
    test_tap_af_modes_hysteresis_restart();
    puts("PASS rear_flash_win");
    return 0;
}
