/*
 * talkman_mag_cal - magnetometer calibration as run by Windows 10 Mobile on the
 * Lumia 950: static 3x3 soft-iron matrix followed by an online hard-iron
 * (sphere fit) estimator.  Clean reimplementation for interoperability.
 *
 * Units: microtesla, in the driver frame (see talkman_mag_from_sensor_q16).
 * No heap, no globals, no libm beyond sqrtf/fabsf.
 * Build with -ffp-contract=off and without -ffast-math, otherwise results drift
 * from the original by rounding.
 */
#ifndef TALKMAN_MAG_CAL_H
#define TALKMAN_MAG_CAL_H

#include <stdbool.h>
#include <stdint.h>

#define TMC_WINDOW 192          /* samples used by one estimate */
#define TMC_RING   384          /* per-axis ring buffer */
#define TMC_HOP    64           /* algorithm steps between two estimates */
#define TMC_STEP_MS 25u         /* nominal algorithm step (40 Hz) */

/* Persisted calibration, identical to the values Windows keeps in the registry
 * (NokiaCalibrationData*): signed fixed point with 4 decimals. */
typedef struct {
    int32_t offset_x;           /* ...Xo */
    int32_t offset_y;           /* ...Yo */
    int32_t offset_z;           /* ...Zo */
    int32_t radius;             /* ...R */
    int32_t residual;           /* ...Rmse */
    int32_t score;              /* ...Unreliability */
    uint32_t coverage;          /* ...Classes */
    uint32_t error_margin;      /* ...ErrorMargin */
} talkman_mag_saved;

typedef struct {
    float raw[3];               /* input, microtesla */
    float corrected[3];         /* after the soft-iron matrix */
    float offset[3];            /* current hard-iron estimate */
    float field[3];             /* corrected - offset: the calibrated field */
    float error_margin;         /* 5, 10, 15, 6/11/16, 90 or 180; lower is better */
    int accuracy;               /* 1 unreliable, 2 approximate, 3 high */
    float radius;               /* field strength of the accepted sphere */
    float residual;             /* relative RMS radial error of that sphere */
    float score;                /* ranking value of the accepted solution, lower is better */
    uint16_t coverage;          /* populated orientation bins (0..14) */
    int steps;                  /* algorithm steps run for this sample */
    bool sample_rejected;       /* input was not finite / out of range */
} talkman_mag_output;

typedef struct {
    float offset[3];
    float radius;
    float residual;
    float score;
    uint16_t coverage;
    float error_margin_u16;     /* stored as float, always a small integer */
} talkman_mag_published;

typedef struct {
    /* soft-iron matrix, row major */
    float matrix[9];
    bool matrix_enabled;

    /* sample history, one ring per axis */
    float ring[3][TMC_RING];
    int32_t write_pos;
    int32_t read_pos;
    int32_t fill;
    uint8_t step_counter;       /* 0..63, an estimate runs when it is 0 */

    /* configuration loaded from storage */
    bool have_saved;
    talkman_mag_saved saved_in;

    /* accepted solution */
    bool have_solution;
    float sol_offset[3];
    float sol_radius;
    float sol_residual;
    float sol_score;
    uint16_t sol_coverage;
    uint16_t sol_margin_floor;  /* error margin never reported below this */
    uint16_t sol_margin;
    uint16_t reject_count;

    /* values published by the last estimate (also the next estimate's input) */
    float out_offset[3];
    float out_radius;
    float out_residual;
    float out_score;
    uint16_t out_coverage;
    uint16_t out_margin;

    /* offsets as last read from / written to storage */
    float stored_offset[3];
    bool stepped;

    /* rate handling */
    uint32_t interval_ms;       /* 0: derive steps from timestamps */
    uint32_t samples_per_step;
    uint32_t steps_per_sample;
    uint32_t sample_counter;
    int64_t last_timestamp_ns;
    int64_t time_credit_ns;
    bool have_timestamp;
} talkman_mag_state;

/* saved may be NULL (no stored calibration). The soft-iron matrix starts as
 * "off"; call talkman_mag_set_matrix afterwards. */
void talkman_mag_init(talkman_mag_state *s, const talkman_mag_saved *saved);

/* Registry style matrix E11..E33, fixed point with 4 decimals, row major.
 * NULL disables the matrix. */
void talkman_mag_set_matrix(talkman_mag_state *s, const int32_t e[9]);

/* Sensor data interval, exactly as the Windows driver does it on every start.
 * Returns 0 on success, -1 for interval 0.
 * Without this call the step rate is derived from the timestamps. */
int talkman_mag_set_interval_ms(talkman_mag_state *s, uint32_t interval_ms);

/* One sensor sample. raw is in microtesla, driver frame. */
void talkman_mag_process(talkman_mag_state *s, const float raw[3],
                         int64_t timestamp_ns, talkman_mag_output *out);

/* Fills *out and returns true when the calibration should be written back
 * (the offset differs from what storage holds). Call when the sensor stops. */
bool talkman_mag_save(talkman_mag_state *s, talkman_mag_saved *out);

/* Raw Q16 gauss triple as delivered by the sensor DSP -> microtesla in the
 * driver frame (x = sensor y, y = sensor x, z = -sensor z). */
void talkman_mag_from_sensor_q16(const int32_t sensor[3], float raw[3]);

/* Soft-iron matrix found in this phone's registry (Mag\0\0\E11..E33). */
extern const int32_t talkman_mag_matrix_lumia950[9];

#endif
