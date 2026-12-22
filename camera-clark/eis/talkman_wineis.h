#ifndef TALKMAN_WINEIS_H
#define TALKMAN_WINEIS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    WINEIS_MAX_SAMPLES = 15,
    WINEIS_OK = 0,
    WINEIS_INVALID = 14,
    WINEIS_MISSING_WINDOW = 29
};

typedef struct {
    int32_t rate[3]; /* Q16 rad/s in WinCore gyro axes */
    uint64_t ns;
} wineis_sample;

typedef struct {
    uint64_t start_ns, end_ns;
    uint32_t count;
    wineis_sample samples[WINEIS_MAX_SAMPLES];
} wineis_window;

typedef struct {
    uint32_t output_width, output_height, input_width, input_height;
    double virtual_margin;
    double alpha, motion;
    int32_t bias[3];
    double orientation[4]; /* w, x, y, z */
    double combined[9];
    double corner_x, corner_y;
    int have_corners;
} wineis_state;

typedef struct {
    /* Row-major inverse map about the image center, with real dimensions
     * factored separately. Use the homogeneous denominator. */
    float matrix[9];
    double margin_x, margin_y;
    int32_t rs_integral[3];
    double frame_rotation[4];
    int stationary, narrowed, held;
} wineis_result;

/* WinCore timing-provider domain. Output is RS start/end, then 3DR
 * start/end. Pass zero for previous_3dr_end_ns at session start. */
int wineis_bounds(uint64_t timestamp_ns, uint32_t fps, float exposure_seconds,
                  uint64_t previous_3dr_end_ns, uint64_t bounds[4]);

int wineis_init(wineis_state *state, uint32_t output_width, uint32_t output_height,
                uint32_t input_width, uint32_t input_height, double virtual_margin);

/* frame_id is the WinCore counter (warm-up <=15). alpha_input is the
 * per-frame float passed by the timing provider (+0x540), in its own domain.
 * On a missing/invalid window, the caller retains its last valid result. */
int wineis_frame(wineis_state *state, uint32_t frame_id, float alpha_input,
                 const wineis_window *rs, const wineis_window *dr, wineis_result *result);

#ifdef __cplusplus
}
#endif
#endif
