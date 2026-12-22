/* Zero-Shutter-Lag (ZSL) history ring policy, Windows-matched frame selection
 * (qccamisp8992.sys:0x0040cb70 ZslFindNearestFrame + 0x0046aa44 lag math),
 * trigger-time resolution, metadata pairing, and exclusion rules for HAL3
 * (N5/N5b, pkt 25 / A1).
 *
 * Opt-in behind persist.vendor.camera.talkman.re16.zsl (default 0):
 *   0 = disabled (zero overhead, unchanged HAL3 behavior)
 *   1 = rear camera ZSL enabled (MaxHistoryFrames=8)
 *   2 = rear + front camera ZSL enabled (front opts in explicitly due to
 *       re16.frontstill 66 ms preview vs 133/200 ms still cap difference)
 *
 * Pure C/C++ logic in this header is directly unit-tested on the host with
 * ASan/UBSan and cross-verified against Unicorn qccamisp8992.sys:0x0040cb70.
 */
#ifndef TALKMAN_ZSL_H
#define TALKMAN_ZSL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TALKMAN_ZSL_PROP     "persist.vendor.camera.talkman.re16.zsl"
#define TALKMAN_ZSL_LAG_PROP "persist.vendor.camera.talkman.re16.zsllagms"

enum {
    /* 1:1 with Windows qccamavs8992.sys:0x004ab57c MaxHistoryFrames=8. */
    TALKMAN_ZSL_MAX_HISTORY_FRAMES = 8u,
    /* Analogous to qccamcore:0x00425794 CCameraMetadata deque. */
    TALKMAN_ZSL_META_SLOTS         = 16u,
    /* Default nShutterLagCompMS=0 (qccamavs:0x004a8ca4 TriggerPreCapture). */
    TALKMAN_ZSL_DEFAULT_LAG_MS     = 0u,
    TALKMAN_ZSL_MAX_LAG_MS         = 500u,
    /* Maximum distance from target timestamp before rejecting stale history. */
    TALKMAN_ZSL_MAX_AGE_100NS      = 5000000ULL, /* 500 ms in 100 ns units */
    /* Sanity allowance for negative skew on an exact sequence match. */
    TALKMAN_ZSL_META_TOL_NS        = 20000000LL, /* 20 ms */
    /* Low-memory guard floor (fail-closed): drop/skip ZSL RAW history below 350 MiB. */
    TALKMAN_ZSL_MIN_AVAIL_MEM_KB   = 358400ULL,
};

enum talkman_zsl_trigger_source {
    TALKMAN_ZSL_TRIG_NONE          = 0,
    TALKMAN_ZSL_TRIG_VENDOR_TAG    = 1, /* QCAMERA3_LUMIA_ZSL_TRIGGER_TIME (1:1 w/ PHOTOTRIGGERTIME) */
    TALKMAN_ZSL_TRIG_SENSOR_TS     = 2, /* Request ANDROID_SENSOR_TIMESTAMP */
    TALKMAN_ZSL_TRIG_CAPTURE_CLOCK = 3, /* CLOCK_MONOTONIC at processCaptureRequest (1:1 w/ 0x004a8d14) */
};

enum talkman_zsl_skip_reason {
    TALKMAN_ZSL_OK              = 0,
    TALKMAN_ZSL_SKIP_DISABLED   = 1,
    TALKMAN_ZSL_SKIP_VIDEO      = 2,
    TALKMAN_ZSL_SKIP_DNG_RAW    = 3,
    TALKMAN_ZSL_SKIP_FRONT      = 4,
    TALKMAN_ZSL_SKIP_FLASH      = 5,
    TALKMAN_ZSL_SKIP_MANUAL     = 6,
    TALKMAN_ZSL_SKIP_AE_LOCK    = 7,
    TALKMAN_ZSL_SKIP_ZOOM       = 8,
    TALKMAN_ZSL_SKIP_NO_HISTORY = 9,
    TALKMAN_ZSL_SKIP_NO_META    = 10,
    TALKMAN_ZSL_SKIP_LOW_MEM    = 11,
    TALKMAN_ZSL_SKIP_NO_REQUEST = 12,
};

enum talkman_zsl_meta_match_mode {
    TALKMAN_ZSL_META_NONE      = 0,
    TALKMAN_ZSL_META_FRAME_IDX = 1, /* exact VFE SOF vb.sequence == driverFrame */
};

struct talkman_zsl_request_flags {
    uint32_t camera;          /* 0 = rear, 1 = front */
    int zsl_prop;             /* persist.vendor.camera.talkman.re16.zsl (0, 1, 2) */
    int is_video;             /* video session or video snapshot */
    int has_raw_stream;       /* explicit RAW16 / DNG output requested */
    int flash_active;         /* flash SINGLE/TORCH, AE flash mode/required, or flash fired */
    int manual_mode;          /* CONTROL_MODE_OFF or AE_MODE_OFF */
    int ae_lock;              /* ANDROID_CONTROL_AE_LOCK_ON */
    int full_fov;             /* 1 iff full sensor FOV (no digital zoom crop) */
};

struct talkman_zsl_meta_entry {
    uint32_t camera;
    uint32_t driver_frame;
    int64_t  timestamp_ns;    /* CAM_INTF_META_SENSOR_TIMESTAMP (start of exposure) */
    int64_t  exposure_ns;     /* CAM_INTF_META_SENSOR_EXPOSURE_TIME */
    int64_t  skew_ns;         /* CAM_INTF_META_SENSOR_ROLLING_SHUTTER_SKEW (0 if unknown) */
    int32_t  iso;
    int      flash_fired;
    int      full_fov;
    int      valid;
    /* N6b: selected historical frame's EXIF flash mode/state for ZSL */
    uint32_t flash_mode;
    int32_t  flash_state;
    int      has_flash_exif;
};

static inline const char *talkman_zsl_trigger_source_name(int src)
{
    switch (src) {
    case TALKMAN_ZSL_TRIG_VENDOR_TAG:    return "vendor-tag";
    case TALKMAN_ZSL_TRIG_SENSOR_TS:     return "sensor-ts";
    case TALKMAN_ZSL_TRIG_CAPTURE_CLOCK: return "capture-clock";
    default:                             return "none";
    }
}

static inline const char *talkman_zsl_meta_match_name(int mode)
{
    switch (mode) {
    case TALKMAN_ZSL_META_FRAME_IDX: return "frame-idx";
    default:                         return "none";
    }
}

static inline const char *talkman_zsl_skip_name(int reason)
{
    switch (reason) {
    case TALKMAN_ZSL_OK:              return "ok";
    case TALKMAN_ZSL_SKIP_DISABLED:   return "disabled";
    case TALKMAN_ZSL_SKIP_VIDEO:      return "video";
    case TALKMAN_ZSL_SKIP_DNG_RAW:    return "dng-raw";
    case TALKMAN_ZSL_SKIP_FRONT:      return "front";
    case TALKMAN_ZSL_SKIP_FLASH:      return "flash";
    case TALKMAN_ZSL_SKIP_MANUAL:     return "manual";
    case TALKMAN_ZSL_SKIP_AE_LOCK:    return "ae-lock";
    case TALKMAN_ZSL_SKIP_ZOOM:       return "zoom";
    case TALKMAN_ZSL_SKIP_NO_HISTORY: return "no-history";
    case TALKMAN_ZSL_SKIP_NO_META:    return "no-meta";
    case TALKMAN_ZSL_SKIP_NO_REQUEST: return "no-request";
    case TALKMAN_ZSL_SKIP_LOW_MEM:    return "low-memory";
    default:                          return "unknown";
    }
}

static inline uint32_t talkman_zsl_clamp_lag_ms(int raw_lag_ms)
{
    if (raw_lag_ms <= 0)
        return 0u;
    if ((uint32_t)raw_lag_ms > TALKMAN_ZSL_MAX_LAG_MS)
        return TALKMAN_ZSL_MAX_LAG_MS;
    return (uint32_t)raw_lag_ms;
}

static inline int talkman_zsl_check_eligibility(const struct talkman_zsl_request_flags *f)
{
    if (!f || f->zsl_prop <= 0)
        return TALKMAN_ZSL_SKIP_DISABLED;
    if (f->is_video)
        return TALKMAN_ZSL_SKIP_VIDEO;
    if (f->has_raw_stream)
        return TALKMAN_ZSL_SKIP_DNG_RAW;
    if (f->camera == 1u && f->zsl_prop < 2)
        return TALKMAN_ZSL_SKIP_FRONT;
    if (f->camera > 1u)
        return TALKMAN_ZSL_SKIP_DISABLED;
    if (f->flash_active)
        return TALKMAN_ZSL_SKIP_FLASH;
    if (f->manual_mode)
        return TALKMAN_ZSL_SKIP_MANUAL;
    if (f->ae_lock)
        return TALKMAN_ZSL_SKIP_AE_LOCK;
    if (!f->full_fov)
        return TALKMAN_ZSL_SKIP_ZOOM;
    return TALKMAN_ZSL_OK;
}

/* Fail-closed ZSL memory gate: /proc/meminfo must be readable and >= 350 MiB. */
static inline int talkman_zsl_mem_allow(int avail_known, uint64_t avail_kb)
{
    if (!avail_known || avail_kb < TALKMAN_ZSL_MIN_AVAIL_MEM_KB)
        return 0;
    return 1;
}

/* Only the same camera and a known VFE sequence can identify the exposure.
 * No measured bound below half a period exists for the two timestamps.
 * Use time only to reject stale/wrapped IDs, never to substitute a neighbour. */
static inline int talkman_zsl_match_meta(
        const struct talkman_zsl_meta_entry *entries,
        uint32_t count,
        uint32_t camera,
        uint32_t raw_frame_idx,
        int64_t raw_buf_ts_ns,
        int *out_mode)
{
    if (out_mode) *out_mode = TALKMAN_ZSL_META_NONE;
    if (!entries || count == 0u || raw_buf_ts_ns <= 0)
        return -1;

    if (!raw_frame_idx)
        return -1;
    int best = -1;
    for (uint32_t i = 0; i < count; ++i) {
        const struct talkman_zsl_meta_entry *e = &entries[i];
        if (!e->valid || e->camera != camera || e->driver_frame != raw_frame_idx ||
                e->timestamp_ns <= 0 || e->exposure_ns <= 0 || e->iso <= 0)
            continue;
        int64_t delta = raw_buf_ts_ns - e->timestamp_ns;
        if (delta < -TALKMAN_ZSL_META_TOL_NS ||
                (delta > 2000000000LL && delta - 200000000LL > e->exposure_ns &&
                 delta - 200000000LL - e->exposure_ns > (e->skew_ns > 0 ? e->skew_ns : 0)))
            continue;
        if (best >= 0)
            return -1; /* ambiguous sequence */
        best = (int)i;
    }
    if (best >= 0 && out_mode) *out_mode = TALKMAN_ZSL_META_FRAME_IDX;
    return best;
}

/* Selects shutter trigger timestamp in nanoseconds by strict priority:
 * 1) QCAMERA3_LUMIA_ZSL_TRIGGER_TIME vendor tag (1:1 w/ Windows PHOTOTRIGGERTIME)
 * 2) CaptureRequest ANDROID_SENSOR_TIMESTAMP
 * 3) CLOCK_MONOTONIC at processCaptureRequest entry (1:1 w/ qccamavs:0x004a8d14)
 */
static inline int64_t talkman_zsl_pick_trigger_ns(
        int64_t vendor_trigger_ns,
        int64_t request_sensor_ts_ns,
        int64_t capture_clock_ns,
        int *out_source)
{
    if (vendor_trigger_ns > 0) {
        if (out_source) *out_source = TALKMAN_ZSL_TRIG_VENDOR_TAG;
        return vendor_trigger_ns;
    }
    if (request_sensor_ts_ns > 0) {
        if (out_source) *out_source = TALKMAN_ZSL_TRIG_SENSOR_TS;
        return request_sensor_ts_ns;
    }
    if (capture_clock_ns > 0) {
        if (out_source) *out_source = TALKMAN_ZSL_TRIG_CAPTURE_CLOCK;
        return capture_clock_ns;
    }
    if (out_source) *out_source = TALKMAN_ZSL_TRIG_NONE;
    return 0;
}

/* Windows qccamisp:0x0046aa44: target_100ns = trigger_100ns - nShutterLagCompMS * 10000. */
static inline uint64_t talkman_zsl_target_100ns(int64_t trigger_ns, uint32_t lag_ms)
{
    if (trigger_ns <= 0)
        return 0ULL;
    uint64_t trigger_100ns = (uint64_t)trigger_ns / 100ULL;
    uint64_t lag_100ns = (uint64_t)lag_ms * 10000ULL;
    return (trigger_100ns > lag_100ns) ? (trigger_100ns - lag_100ns) : 0ULL;
}

/* Exact port of Windows qccamisp8992.sys:0x0040cb70 (ZslFindNearestFrame):
 * Scans candidate LUT timestamps (in 100 ns units) in order [0..count-1].
 * Updates best whenever |ts[i] - target| <= best_diff (later entry wins exact ties),
 * and stops on an exact match when updating the initial candidate. */
static inline int talkman_zsl_find_nearest_100ns(
        const uint64_t *timestamps_100ns,
        uint32_t count,
        uint64_t target_100ns,
        uint64_t *out_diff_100ns)
{
    if (!timestamps_100ns || count == 0u)
        return -1;
    int best = 0;
    uint64_t best_diff = (timestamps_100ns[0] >= target_100ns)
        ? (timestamps_100ns[0] - target_100ns)
        : (target_100ns - timestamps_100ns[0]);
    /* 0x40cbc8 tests count, not the initial difference. Only an update
     * inside the loop tests zero (0x40cc06..0x40cc0e). */
    for (uint32_t i = 1u; i < count; i++) {
        uint64_t ts = timestamps_100ns[i];
        uint64_t diff = (target_100ns >= ts) ? (target_100ns - ts) : (ts - target_100ns);
        if (diff <= best_diff) {
            best = (int)i;
            best_diff = diff;
            if (diff == 0ULL)
                break;
        }
    }
    if (out_diff_100ns)
        *out_diff_100ns = best_diff;
    return best;
}

#ifdef __cplusplus
}
#endif

#endif /* TALKMAN_ZSL_H */
