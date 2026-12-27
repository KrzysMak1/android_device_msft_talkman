/* Rear camera AUTO/ON flash preview routing to Windows AE with early,
 * hysteretic, slew-limited hand-over to the native flash route.
 *
 * Switch: persist.vendor.camera.talkman.re16.rearflashwin=1 (off by default,
 * latched at stream start). When off, talkman_aec_select_route() executes the
 * exact existing aec_live.c route selection unchanged.
 *
 * NOT 1:1 with Windows: Windows runs a single unified AE and decides on flash
 * itself; here two AEs share the sensor, so the dark-zone thresholds, frame
 * debounce counts, settle window, and per-SOF exposure slew are heuristics. */
#ifndef TALKMAN_REAR_FLASH_WIN_H
#define TALKMAN_REAR_FLASH_WIN_H

#include <stdint.h>
#include <string.h>

#define TALKMAN_REAR_FLASH_WIN_PROP "persist.vendor.camera.talkman.re16.rearflashwin"

/* Exposure product thresholds (exposure_us * total_gain), anchored to the
 * 240,000 us*x (30 ms @ ISO 400 / 8x) flash point in talkman_flash_logic.h:
 * enter native early (~0.6 EV brighter) so native AE settles in closed loop
 * before flash is needed; exit back to Windows ~0.54 EV brighter still.
 * NOT 1:1 with Windows. */
#define TALKMAN_REAR_FLASH_DARK_ENTER 160000.0
#define TALKMAN_REAR_FLASH_DARK_EXIT  110000.0

/* Hysteresis and settle parameters (NOT 1:1 with Windows). */
#define TALKMAN_REAR_FLASH_ENTER_DECISION_FRAMES 3u
#define TALKMAN_REAR_FLASH_ENTER_DARK_FRAMES     4u
#define TALKMAN_REAR_FLASH_EXIT_FRAMES           12u
#define TALKMAN_REAR_FLASH_SETTLE_US             400000ull
#define TALKMAN_REAR_FLASH_SLEW_STEP             1.12
#define TALKMAN_REAR_FLASH_SLEW_FRAMES           16u

struct talkman_rear_flash_win {
    unsigned enabled;
    unsigned native_route;
    unsigned enter_decision_cnt;
    unsigned enter_dark_cnt;
    unsigned exit_clear_cnt;
    unsigned had_led;
    unsigned slew_frames;
    unsigned last_route;
    uint32_t last_led_mode;
    uint64_t led_active_us;
    double last_applied_product;
};

struct talkman_rear_flash_input {
    uint64_t now_us;
    uint64_t reply_received_us;
    unsigned profile;
    int selected;
    int active;
    int manual;
    int locked;
    int has_reply;
    int flash_native_prop;
    uint32_t led_mode;   /* ctx+0x1254: 0 OFF, 1 AUTO, 2 ON, 3 TORCH, 4 SINGLE */
    unsigned out60;      /* out+0x60: native LED estimation flag */
    unsigned out68;      /* out+0x68: native LED/flash active flag */
    unsigned out90;      /* out+0x90: native AUTO flash_needed decision */
    unsigned preflash;   /* ctx+0x8d2c: AIS pre-flash active */
    unsigned focus_led;  /* ctx+0x8d40: AIS LED focus assist active */
    unsigned strobe;     /* ctx+0x8d68: AIS strobe active */
    unsigned led_est_af; /* ctx+0x8d3c: AIS LED estimation for AF */
    uint32_t fnf_led_flags;
    uint64_t fnf_led_since_us;
    double native_product;
    double windows_product;
};

static inline int talkman_rear_flash_win_enabled(int len, char value)
{
    return len == 1 && value == '1';
}

static inline void talkman_rear_flash_win_reset(struct talkman_rear_flash_win *st, unsigned enabled)
{
    memset(st, 0, sizeof(*st));
    st->enabled = enabled ? 1u : 0u;
    st->last_route = 2u; /* inactive until first SOF */
}

static inline int talkman_rear_flash_active_led(const struct talkman_rear_flash_input *in)
{
    return in->out60 || in->out68 || in->preflash || in->focus_led ||
           in->strobe || in->led_est_af || in->led_mode > 2u;
}

/* Route selector used directly by aec_live.c.
 * Returns the existing fallback reason code (0 = Windows, 1..6 = native).
 * When *out_slew_active is set to 1, the caller should slew-limit the applied
 * exposure product from st->last_applied_product (never set during active LED). */
static inline unsigned talkman_aec_select_route(struct talkman_rear_flash_win *st,
        const struct talkman_rear_flash_input *in, unsigned *out_slew_active)
{
    if (out_slew_active)
        *out_slew_active = 0u;

    /* Default-off path: bit-for-bit identical to the existing aec_live.c logic. */
    if (!st || !st->enabled || in->profile != 0u) {
        const int flash = in->out60 || in->out68 || in->out90 ||
                          in->preflash || in->focus_led || in->strobe;
        const int native_metering = (in->profile == 0u) &&
                                    (in->led_mode == 1u || in->led_mode == 2u) &&
                                    in->flash_native_prop;
        return in->selected != 2 ? 1u :
               !in->active       ? 2u :
               in->manual        ? 3u :
               native_metering   ? 6u :
               flash             ? 4u :
               !in->has_reply    ? 5u : 0u;
    }

    if (in->selected != 2) {
        st->last_route = 1u;
        return 1u;
    }
    if (!in->active) {
        st->last_route = 2u;
        return 2u;
    }
    if (in->manual) {
        st->slew_frames = 0u;
        st->last_route = 3u;
        return 3u;
    }

    const int active_led = talkman_rear_flash_active_led(in);
    if (active_led || in->fnf_led_flags) {
        st->led_active_us = in->now_us;
        st->had_led = 1u;
    }

    /* Post-LED dark settle applies only after an LED sequence actually ran. */
    const int led_settled = !active_led && !in->fnf_led_flags &&
            (!st->led_active_us ||
             (in->now_us >= st->led_active_us &&
              in->now_us - st->led_active_us >= TALKMAN_REAR_FLASH_SETTLE_US));
    const int reply_post_led = !st->led_active_us ||
            (in->reply_received_us >= st->led_active_us &&
             in->reply_received_us - st->led_active_us >= TALKMAN_REAR_FLASH_SETTLE_US);

    unsigned route = 0u;
    unsigned slew = 0u;

    if (in->led_mode == 0u) {
        /* Flash OFF: if an LED sequence just ended, wait for dark settle before
         * returning to Windows; otherwise return immediately with slew. */
        if (active_led || !led_settled) {
            st->native_route = 1u;
            st->exit_clear_cnt = 0u;
            st->enter_decision_cnt = 0u;
            st->enter_dark_cnt = 0u;
            st->slew_frames = 0u;
            route = 4u;
        } else if (in->out90 && !st->native_route) {
            /* Preserve legacy safety if native somehow asserts flash_needed in OFF. */
            route = 4u;
        } else {
            if (st->native_route || (st->last_route != 0u && st->last_route != 2u)) {
                if (st->last_applied_product > 0.0)
                    st->slew_frames = TALKMAN_REAR_FLASH_SLEW_FRAMES;
            }
            st->native_route = 0u;
            st->had_led = 0u;
            st->enter_decision_cnt = 0u;
            st->enter_dark_cnt = 0u;
            st->exit_clear_cnt = 0u;
            route = (in->has_reply && reply_post_led) ? 0u : 5u;
            slew = (route == 0u && st->slew_frames > 0u) ? 1u : 0u;
        }
    } else if (in->led_mode > 2u) {
        /* TORCH (3) / SINGLE (4): native owns unconditionally, no slew override. */
        st->native_route = 1u;
        st->enter_decision_cnt = 0u;
        st->enter_dark_cnt = 0u;
        st->exit_clear_cnt = 0u;
        st->slew_frames = 0u;
        route = 4u;
    } else {
        /* Rear AUTO (1) or ON (2). */
        if (active_led) {
            /* Immediate 0-frame hand-over for precapture/preflash/AF-assist/strobe.
             * Never slew-modify an active LED/precapture exposure. */
            st->native_route = 1u;
            st->enter_decision_cnt = 0u;
            st->enter_dark_cnt = 0u;
            st->exit_clear_cnt = 0u;
            st->slew_frames = 0u;
            route = 4u;
        } else if (!st->native_route) {
            st->exit_clear_cnt = 0u;
            if (!in->locked && in->led_mode == 1u) {
                /* AUTO: hand over early on confirmed native flash-needed decision
                 * OR confirmed Windows dark exposure approaching flash threshold. */
                if (in->out90)
                    ++st->enter_decision_cnt;
                else
                    st->enter_decision_cnt = 0u;

                if (in->has_reply && in->windows_product >= TALKMAN_REAR_FLASH_DARK_ENTER)
                    ++st->enter_dark_cnt;
                else
                    st->enter_dark_cnt = 0u;

                if (st->enter_decision_cnt >= TALKMAN_REAR_FLASH_ENTER_DECISION_FRAMES ||
                    st->enter_dark_cnt >= TALKMAN_REAR_FLASH_ENTER_DARK_FRAMES) {
                    st->native_route = 1u;
                    st->had_led = 0u;
                    st->enter_decision_cnt = 0u;
                    st->enter_dark_cnt = 0u;
                    if (st->last_applied_product > 0.0)
                        st->slew_frames = TALKMAN_REAR_FLASH_SLEW_FRAMES;
                    route = 4u;
                    slew = st->slew_frames > 0u ? 1u : 0u;
                }
            } else if (in->led_mode == 2u) {
                st->enter_decision_cnt = 0u;
                st->enter_dark_cnt = 0u;
            }

            if (!st->native_route) {
                if (in->has_reply && reply_post_led) {
                    if (st->last_route != 0u && st->last_route != 2u &&
                        st->last_applied_product > 0.0 && !st->slew_frames)
                        st->slew_frames = TALKMAN_REAR_FLASH_SLEW_FRAMES;
                    route = 0u;
                    slew = st->slew_frames > 0u ? 1u : 0u;
                } else {
                    route = 5u;
                }
            }
        } else {
            /* Currently on native route; require full settle + hysteresis before
             * returning to Windows so the route cannot flip on consecutive frames. */
            int can_exit = !in->locked && led_settled && in->has_reply && reply_post_led;
            if (can_exit && in->led_mode == 1u) {
                can_exit = !in->out90 &&
                           in->windows_product > 0.0 &&
                           in->windows_product <= TALKMAN_REAR_FLASH_DARK_EXIT &&
                           (in->native_product <= 0.0 ||
                            in->native_product <= TALKMAN_REAR_FLASH_DARK_EXIT);
            }
            if (can_exit) {
                if (++st->exit_clear_cnt >= TALKMAN_REAR_FLASH_EXIT_FRAMES) {
                    st->native_route = 0u;
                    st->had_led = 0u;
                    st->exit_clear_cnt = 0u;
                    st->enter_decision_cnt = 0u;
                    st->enter_dark_cnt = 0u;
                    if (st->last_applied_product > 0.0)
                        st->slew_frames = TALKMAN_REAR_FLASH_SLEW_FRAMES;
                    route = 0u;
                    slew = st->slew_frames > 0u ? 1u : 0u;
                } else {
                    route = 4u;
                    slew = (!st->had_led && st->slew_frames > 0u) ? 1u : 0u;
                }
            } else {
                st->exit_clear_cnt = 0u;
                route = 4u;
                slew = (!st->had_led && st->slew_frames > 0u) ? 1u : 0u;
            }
        }
    }

    st->last_led_mode = in->led_mode;
    st->last_route = route;
    if (out_slew_active)
        *out_slew_active = slew;
    return route;
}

/* Bound the SOF-to-SOF product change during a hand-over. Returns the target
 * unchanged and ends the slew window once within one step of last_applied. */
static inline double talkman_rear_flash_slew_step(struct talkman_rear_flash_win *st,
        double target_product)
{
    if (!st || !st->slew_frames || !(st->last_applied_product > 0.0) || !(target_product > 0.0))
        return target_product;
    const double lo = st->last_applied_product / TALKMAN_REAR_FLASH_SLEW_STEP;
    const double hi = st->last_applied_product * TALKMAN_REAR_FLASH_SLEW_STEP;
    if (target_product >= lo && target_product <= hi) {
        st->slew_frames = 0u;
        return target_product;
    }
    --st->slew_frames;
    return target_product < lo ? lo : hi;
}

/* Adjust (lines, gain, iso) to match target_product. Adjusts gain first so
 * shutter / anti-banding grid alignment is preserved whenever gain is in range;
 * falls back to adjusting lines when gain reaches [1.0, max_gain]. Returns 1 if
 * modified, 0 if unchanged or invalid. */
static inline int talkman_rear_flash_adjust_exposure(double target_product,
        uint32_t ll, uint32_t vt, uint32_t max_lines, float max_gain,
        uint32_t *lines, float *gain, uint32_t *iso)
{
    if (!(target_product > 0.0) || !ll || !vt || !max_lines || !(max_gain >= 1.0f) ||
        !lines || !gain || !iso || !*lines || !(*gain >= 1.0f && *gain <= 256.0f))
        return 0;

    const uint32_t orig_lines = *lines;
    const float orig_gain = *gain;
    const double cur_us = (double)orig_lines * (double)ll * 1000000.0 / (double)vt;
    if (!(cur_us > 0.0))
        return 0;

    double want_gain = target_product / cur_us;
    uint32_t new_lines = orig_lines;
    float new_gain = orig_gain;

    if (want_gain >= 1.0 && want_gain <= (double)max_gain) {
        new_gain = (float)want_gain;
    } else {
        new_gain = want_gain < 1.0 ? 1.0f : max_gain;
        double want_lines = target_product * (double)vt /
                            (1000000.0 * (double)ll * (double)new_gain) + 0.5;
        if (want_lines < 1.0)
            want_lines = 1.0;
        if (want_lines > (double)max_lines)
            want_lines = (double)max_lines;
        new_lines = (uint32_t)want_lines;
    }

    if (new_lines == orig_lines && new_gain == orig_gain)
        return 0;

    if (*iso > 0u) {
        double scaled = (double)(*iso) * (double)new_gain / (double)orig_gain + 0.5;
        if (scaled < 1.0)
            scaled = 1.0;
        *iso = (uint32_t)scaled;
    }
    *lines = new_lines;
    *gain = new_gain;
    return 1;
}

static inline void talkman_rear_flash_note_applied(struct talkman_rear_flash_win *st,
        double applied_product)
{
    if (st && applied_product > 0.0)
        st->last_applied_product = applied_product;
}

#endif
