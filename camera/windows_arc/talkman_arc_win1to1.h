/* N6: Unified Windows 1:1 ARC (Icaros) input helpers (rear IMX230 + front OV5693).
 *
 * Strictly gated behind persist.vendor.camera.talkman.re16.arcwin1to1=1 (default 0).
 * Pure C/C++ header so every formula and parser is unit-tested on the host with
 * ASan/UBSan and cross-checked against original Windows ARM code via Unicorn.
 */
#ifndef TALKMAN_ARC_WIN1TO1_H
#define TALKMAN_ARC_WIN1TO1_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "../talkman_frameboard.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ARC_WIN1TO1_PROP "persist.vendor.camera.talkman.re16.arcwin1to1"

/* Windows qccamcore8992.sys:0x0048bf84 / 0x0048ec0c factory HW ISP DG cap:
 * IEEE-754 0x407f5c29 = 3.99f -> (uint32_t)(3.99f * 256.0f) = 1021 (0x3fd). */
enum {
    ARC_WIN_ISP_DG_CAP_Q8   = 1021u,
    ARC_WIN_LSC_LIVE_MAGIC  = 0x4C534331u, /* "1CSL" */
    ARC_WIN_LSC_LIVE_VER    = 1u,
    ARC_WIN_LSC_POINTS      = 17u * 13u,
    ARC_WIN_LSC_FLOATS      = 4u * ARC_WIN_LSC_POINTS,
    ARC_WIN_LSC_MAX_AGE_US  = 2000000u,    /* 2 s freshness window */
    ARC_FRAME_V2_MAGIC      = 0x32463341u, /* "A3F2" */
    ARC_FRAME_V2_SLOTS      = 16u,
    ARC_SOF_ACK_MAGIC       = 0x314B4341u, /* "ACK1" */
    ARC_SOF_ACK_SLOTS       = 32u,
    ARC_SOF_PIPELINE_DELAY  = 2u,          /* IMX230 & Ducati N+2 latch delay */
};

enum arc_frame_v2_source {
    ARC_F2_SRC_ISO_SPLIT = 0u,
    ARC_F2_SRC_F3_PIX4   = 1u,
    ARC_F2_SRC_SOF_ACK   = 2u,
};

/* Windows sensor capability BaseISO passed as cap[7] into qccamcore:0x00451de4
 * -> AE ctor 0x00488524 -> [AE+0x11c] (verified 4/4 real Lumia 950 MakerNotes:
 * rear 1175->229, 1044->203 [base 50]; front 1571->613, 1650->644 [base 100]). */
static inline uint32_t talkman_arc_win_base_iso(unsigned camera)
{
    return camera ? 100u : 50u;
}

/* Exact port of qccamcore8992.sys:0x00539028 (TotalDG = (PreStatsISPDG * SensorDG) >> 8)
 * and 0x0048aaf6..0x0048ab08:
 *   r2 = AG_Q8 * TotalDG_Q8
 *   r3 = (r2 * base_iso) >> 16   -> AECResults.ISOValue (+0x44)
 */
static inline uint32_t talkman_arc_win_iso_value(unsigned camera,
        uint32_t ag_q8, uint32_t dg_sensor_q8, uint32_t dg_isp_q8)
{
    if (camera > 1u || ag_q8 < 256u || dg_sensor_q8 < 256u || dg_isp_q8 < 256u)
        return 0u;
    uint64_t total_dg_q8 = ((uint64_t)dg_isp_q8 * (uint64_t)dg_sensor_q8) >> 8;
    if (total_dg_q8 < 256u)
        total_dg_q8 = 256u;
    uint64_t base = talkman_arc_win_base_iso(camera);
    uint64_t iso = ((uint64_t)ag_q8 * total_dg_q8 * base) >> 16;
    if (iso < base)
        iso = base;
    if (iso > 51200u)
        iso = 51200u;
    return (uint32_t)iso;
}

/* Exact port of qccamcore8992.sys:0x0048ee84 (FUN_0048ee84 lines 43..59):
 * Splits total digital gain (Q8) into CResults+0x24 (isp_dg_q8) and
 * CResults+0x20 (sensor_dg_q8). When flash state == 2, cap is forced to 0x100.
 * Truncation matches ARM vcvt.u32.f64 (round toward zero). */
static inline void talkman_arc_win_gain_split_dg(uint32_t total_dg_q8,
        int flash_state_2, uint32_t *out_dg_sensor_q8, uint32_t *out_dg_isp_q8)
{
    uint32_t cap = flash_state_2 ? 256u : (uint32_t)ARC_WIN_ISP_DG_CAP_Q8;
    if (total_dg_q8 < 256u)
        total_dg_q8 = 256u;
    if (total_dg_q8 > cap) {
        double sdg = ((double)total_dg_q8 * 256.0) / (double)cap;
        uint32_t s = (uint32_t)sdg;
        if (s < 256u) s = 256u;
        if (out_dg_isp_q8) *out_dg_isp_q8 = cap;
        if (out_dg_sensor_q8) *out_dg_sensor_q8 = s;
    } else {
        if (out_dg_sensor_q8) *out_dg_sensor_q8 = 256u;
        if (out_dg_isp_q8) *out_dg_isp_q8 = total_dg_q8;
    }
}

/* Converts Android Clark base-50 ISO into (AG_Q8, SensorDG_Q8, IspDG_Q8) using
 * each sensor's SMIA++ AG quantization + Windows qccamcore:0x0048ee84 DG split. */
static inline int talkman_arc_win_gain_split(unsigned camera,
        uint32_t android_iso_base50, int flash_active,
        uint32_t *out_ag_q8, uint32_t *out_dg_sensor_q8, uint32_t *out_dg_isp_q8)
{
    if (camera > 1u || android_iso_base50 < 50u || android_iso_base50 > 51200u)
        return 0;
    uint64_t total_q8 = ((uint64_t)android_iso_base50 * 256ULL + 25ULL) / 50ULL;
    if (total_q8 < 256ULL)
        total_q8 = 256ULL;
    uint32_t ag_q8 = 256u;
    if (camera == 0u) {
        /* Rear IMX230: SMIA++ 10-bit AG (max 8x = 2048 Q8, code 0..448). */
        uint32_t req_q8 = total_q8 > 2048ULL ? 2048u : (uint32_t)total_q8;
        double ag_req = (double)req_q8 / 256.0;
        uint32_t code = ag_req > 1.0 ? (uint32_t)(512.0 - 512.0 / ag_req) : 0u;
        if (code > 448u) code = 448u;
        uint32_t denom = 512u - code;
        ag_q8 = (131072u + denom / 2u) / denom;
    } else {
        /* Front Ducati (OV5693): SMIA++ 16-code AG steps (0x412ea0, max 8x). */
        uint32_t req_q8 = total_q8 > 2048ULL ? 2048u : (uint32_t)total_q8;
        uint32_t code = req_q8 > 256u ? (((req_q8 - 256u) * 256u) / req_q8) & ~15u : 0u;
        if (code > 224u) code = 224u;
        ag_q8 = 65536u / (256u - code);
    }
    if (ag_q8 < 256u) ag_q8 = 256u;
    uint64_t rem_dg_q8 = (total_q8 * 256ULL + ag_q8 / 2u) / ag_q8;
    if (rem_dg_q8 < 256ULL) rem_dg_q8 = 256ULL;
    if (rem_dg_q8 > 65535ULL) rem_dg_q8 = 65535ULL;

    uint32_t sdg = 256u, idg = 256u;
    talkman_arc_win_gain_split_dg((uint32_t)rem_dg_q8, flash_active, &sdg, &idg);

    /* Enforce hardware sensor DG ceiling (rear IMX230 4057, front Ducati 511). */
    const uint32_t max_sdg = camera ? 511u : 4057u;
    if (sdg > max_sdg) {
        uint64_t excess_idg = ((uint64_t)idg * sdg + max_sdg / 2u) / max_sdg;
        sdg = max_sdg;
        idg = excess_idg > 65535ULL ? 65535u : (uint32_t)excess_idg;
    }
    if (idg < 256u) idg = 256u;
    if (out_ag_q8) *out_ag_q8 = ag_q8;
    if (out_dg_sensor_q8) *out_dg_sensor_q8 = sdg;
    if (out_dg_isp_q8) *out_dg_isp_q8 = idg;
    return 1;
}

static inline uint32_t talkman_arc_fnv1a(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

/* ============================================================================
 * Live stateful Windows LSC (0x4977b8 + 0x4d5420 + 0x4d579c IIR) from
 * lsc_isp_bridge.c -> talkman-icarosd.
 * ============================================================================ */
struct talkman_win_lsc_live {
    uint32_t magic;
    uint32_t version;
    uint32_t camera;
    uint32_t frame;
    uint32_t cct;
    uint32_t awb_mode;
    uint32_t gain_q8;
    uint32_t iir_active;
    uint32_t lux_bits;
    uint32_t strength_bits;
    uint64_t time_us;
    float    gains[ARC_WIN_LSC_FLOATS]; /* 4 planes of 221 floats: R, Gr, B, Gb (qccamcore order) */
    uint32_t checksum;
};

static inline const char *talkman_win_lsc_live_path(unsigned camera)
{
    return camera ? "/data/vendor/camera/windows-lsc-live-front.bin"
                  : "/data/vendor/camera/windows-lsc-live-rear.bin";
}

static inline uint32_t talkman_win_lsc_live_checksum(const struct talkman_win_lsc_live *rec)
{
    return talkman_arc_fnv1a(rec, offsetof(struct talkman_win_lsc_live, checksum));
}

static inline int talkman_win_lsc_live_valid(const struct talkman_win_lsc_live *rec,
        unsigned camera, uint64_t now_us, uint64_t max_age_us)
{
    if (!rec || camera > 1u)
        return 0;
    if (rec->magic != ARC_WIN_LSC_LIVE_MAGIC || rec->version != ARC_WIN_LSC_LIVE_VER ||
        rec->camera != camera || rec->cct < 1000u || rec->cct > 20000u ||
        rec->gain_q8 < 256u || rec->gain_q8 > 65535u || !rec->time_us)
        return 0;
    if (rec->checksum != talkman_win_lsc_live_checksum(rec))
        return 0;
    if (now_us && (now_us < rec->time_us || now_us - rec->time_us > max_age_us))
        return 0;
    for (unsigned i = 0; i < ARC_WIN_LSC_FLOATS; ++i) {
        if (!isfinite(rec->gains[i]) || rec->gains[i] < 1.0f || rec->gains[i] > 16.0f)
            return 0;
    }
    return 1;
}

/* Packs qccamcore 4-plane order (R, Gr, B, Gb) into Camera2 17x13x4 site order
 * matching arc_read_lsc() / talkman_arc_lsc_input.inc:
 *   Rear (camera=0):  [R, Gb, Gr, B] (because arc_read_lsc swaps G1/G2 for rear GBRG)
 *   Front (camera=1): [R, Gr, Gb, B] (front GRBG has Gr on even rows)
 * Identical to arc_grid_pack() in arc_raw_stats.h. */
static inline void talkman_win_lsc_live_pack(unsigned camera,
        const float src_planes[ARC_WIN_LSC_FLOATS], float dst_interleaved[ARC_WIN_LSC_FLOATS])
{
    const float *r  = src_planes + 0 * ARC_WIN_LSC_POINTS;
    const float *gr = src_planes + 1 * ARC_WIN_LSC_POINTS;
    const float *b  = src_planes + 2 * ARC_WIN_LSC_POINTS;
    const float *gb = src_planes + 3 * ARC_WIN_LSC_POINTS;
    for (unsigned i = 0; i < ARC_WIN_LSC_POINTS; ++i) {
        dst_interleaved[i * 4u + 0u] = r[i];
        dst_interleaved[i * 4u + 1u] = camera ? gr[i] : gb[i];
        dst_interleaved[i * 4u + 2u] = camera ? gb[i] : gr[i];
        dst_interleaved[i * 4u + 3u] = b[i];
    }
}

static inline int talkman_win_lsc_live_read(const char *path, unsigned camera,
        uint64_t now_us, uint64_t max_age_us, struct talkman_win_lsc_live *out)
{
    if (!path || !out || camera > 1u)
        return 0;
    /* NOT 1:1 with Windows. Preserve latest-only and all legacy validation. */
    int live = fb_read(camera, FB_LSC, FB_LATEST, 0, 0, out, sizeof(*out));
    if (live >= 0) return live && talkman_win_lsc_live_valid(out, camera, now_us, max_age_us);
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return 0;
    struct stat st;
    int ok = !fstat(fd, &st) && S_ISREG(st.st_mode) &&
             st.st_size == (off_t)sizeof(*out) &&
             pread(fd, out, sizeof(*out), 0) == (ssize_t)sizeof(*out);
    close(fd);
    return ok && fb_legacy_current(camera, out->time_us) &&
           talkman_win_lsc_live_valid(out, camera, now_us, max_age_us);
}

/* ============================================================================
 * Extended per-frame 3A/flash/EXIF datagram (64 B, magic A3F2) over the
 * existing @talkman_arc_hal_lsc abstract socket (no collision with 24 B
 * arc_lifecycle_msg, 48 B arc_frame, or 3544/3552 B talkman_arc_hal_lsc).
 * ============================================================================ */
struct arc_frame_v2 {
    uint64_t raw_ns;
    uint64_t exposure_ns;
    uint32_t magic;
    uint32_t camera;
    uint32_t frame;
    uint32_t iso;            /* Android base-50 ISO from CaptureResult */
    uint32_t ag;             /* Q8 */
    uint32_t dg;             /* sensor DG Q8 */
    uint32_t isp_dg;         /* ISP PreStats DG Q8 (0 -> derive) */
    uint32_t exif_flash_mode;/* EXIF flash mode bits (bit 0 OR'd by Icaros if flash_power != 0) */
    uint8_t  source;         /* enum arc_frame_v2_source */
    uint8_t  flash_power;    /* 0..100 (Windows qccamcore:0x00539028: flash_fired ? 100 : 0) */
    int8_t   ev_sixths;      /* EV compensation in 1/6 EV steps (-36..+36) */
    uint8_t  awb_mode;       /* Icaros Settings.AwbMode (0=auto, 1..9) */
    uint8_t  orient_flip;    /* SensorOrientation.Flip (0/1) */
    uint8_t  orient_mirror;  /* SensorOrientation.Mirror (0/1) */
    uint8_t  has_ev_awb;     /* bit0: ev valid, bit1: awb valid, bit2: flash valid */
    uint8_t  reserved0;
    uint32_t reserved1;
    uint32_t reserved2;
};

typedef char arc_frame_v2_size_check[sizeof(struct arc_frame_v2) == 64 ? 1 : -1];

static inline int arc_frame_v2_valid(const struct arc_frame_v2 *f)
{
    return f && f->magic == ARC_FRAME_V2_MAGIC &&
           !f->reserved0 && !f->reserved1 && !f->reserved2 &&
           f->camera <= 1u && f->frame != 0u && f->raw_ns != 0u &&
           f->exposure_ns >= 500ULL && f->exposure_ns <= 32000000000ULL &&
           f->iso >= 50u && f->iso <= 51200u &&
           f->ag >= 256u && f->ag <= 2048u &&
           f->dg >= 256u && f->dg <= (f->camera ? 511u : 4057u) &&
           (f->isp_dg == 0u || (f->isp_dg >= 256u && f->isp_dg <= 65535u)) &&
           f->source <= ARC_F2_SRC_SOF_ACK &&
           f->flash_power <= 100u &&
           f->ev_sixths >= -36 && f->ev_sixths <= 36 &&
           f->awb_mode <= 9u &&
           f->orient_flip <= 1u && f->orient_mirror <= 1u;
}

/* N6b: Selects VFE driver frame key for SOF-ACK / F3 lookups (metadata VFE
 * frame_idx takes precedence because per-stream RAW/snapshot indices are not
 * aligned with VFE metadata sequence). */
static inline uint32_t talkman_arc_select_vfe_frame(uint32_t metadata_frame,
        uint32_t raw_frame, uint32_t snap_frame)
{
    if (metadata_frame)
        return metadata_frame;
    if (raw_frame)
        return raw_frame;
    return snap_frame;
}

/* N6b/W1: Deduplicating ring upsert for arc_frame_v2 ("latest wins" for equal
 * or higher source priority: sof-ack > f3-pix4 > iso-split; never downgrades an
 * existing higher-priority record for the same (camera, raw_ns)). */
static inline void arc_frame_v2_store(struct arc_frame_v2 *frames, unsigned n,
        unsigned *next_slot, const struct arc_frame_v2 *f)
{
    if (!frames || !n || !next_slot || !arc_frame_v2_valid(f))
        return;
    for (unsigned i = 0; i < n; ++i) {
        if (frames[i].magic == ARC_FRAME_V2_MAGIC &&
            frames[i].camera == f->camera && frames[i].raw_ns == f->raw_ns) {
            if (f->source < frames[i].source)
                return;
            frames[i] = *f;
            return;
        }
    }
    frames[(*next_slot)++ % n] = *f;
}

static inline int arc_frame_v2_match(const struct arc_frame_v2 *frames, unsigned n,
        unsigned camera, const uint32_t h[14], uint32_t pkt_iso,
        struct arc_frame_v2 *out, uint32_t *out_isp_q8)
{
    if (!frames || !n || !h || !out || !out_isp_q8 || camera > 1u)
        return 0;
    uint64_t ts = ((uint64_t)h[11] << 32) | h[10];
    if (!ts || !h[7])
        return 0;
    const struct arc_frame_v2 *best = NULL;
    for (unsigned i = 0; i < n; ++i) {
        if (frames[i].raw_ns != ts || frames[i].camera != camera)
            continue;
        if (!arc_frame_v2_valid(frames + i))
            continue;
        /* N6b: latest valid datagram for (camera, raw_ns) wins instead of
         * silently falling back when HWI and talkmanArcApply both publish. */
        best = frames + i;
    }
    if (!best)
        return 0;
    if (best->iso != pkt_iso || (best->exposure_ns + 500ULL) / 1000ULL != (uint64_t)h[7])
        return 0;
    uint32_t isp = best->isp_dg;
    if (isp < 256u) {
        const uint64_t divisor = 50ULL * best->ag * best->dg;
        uint64_t q = ((uint64_t)best->iso * 256ULL * 256ULL * 256ULL + divisor / 2ULL) / divisor;
        if (q > 65535ULL)
            return 0;
        isp = q < 256ULL ? 256u : (uint32_t)q;
    }
    *out = *best;
    *out_isp_q8 = isp;
    return 1;
}

/* ============================================================================
 * SOF-indexed physical ACK ring (replaces F3's 4-stable-PIX heuristic under
 * re16.arcwin1to1=1; handles AE ramps, arcstill jumps, and integration_shift>0).
 * ============================================================================ */
struct arc_sof_ack_entry {
    uint32_t magic;
    uint32_t camera;
    uint32_t latched_frame;    /* sof_frame + pipeline_delay (2) for transitions, or sof_frame when stable */
    uint32_t ack_sof_frame;    /* VFE PIX_EPOCH0 frame when ACK was observed */
    uint32_t generation;
    uint32_t sequence;
    uint32_t analog_code;
    uint32_t digital_code;
    uint32_t coarse_lines;
    uint32_t integration_shift;/* 0..7 -> effective lines = coarse_lines << shift */
    uint64_t ack_us;           /* monotonic us of CCI ioctl completion */
    uint64_t epoch_us;         /* monotonic us of VFE PIX_EPOCH0 */
    uint32_t checksum;
};

static inline const char *arc_sof_ack_path(unsigned camera)
{
    return camera ? "/data/vendor/camera/arc-sof-ack-front.bin"
                  : "/data/vendor/camera/arc-sof-ack-rear.bin";
}

static inline uint32_t arc_sof_ack_checksum(const struct arc_sof_ack_entry *e)
{
    return talkman_arc_fnv1a(e, offsetof(struct arc_sof_ack_entry, checksum));
}

static inline int arc_sof_ack_match(const struct arc_sof_ack_entry *e,
        unsigned camera, unsigned frame, uint64_t raw_ns, uint64_t et_ns,
        unsigned *out_ag_q8, unsigned *out_dg_q8)
{
    if (!e || camera > 1u || !frame || !raw_ns || !et_ns || et_ns > 32000000000ULL)
        return 0;
    if (e->magic != ARC_SOF_ACK_MAGIC || e->checksum != arc_sof_ack_checksum(e))
        return 0;
    if (e->camera != camera || e->latched_frame != frame || !e->generation || !e->sequence)
        return 0;
    if (e->ack_sof_frame != frame &&
        !(e->ack_sof_frame < frame && frame - e->ack_sof_frame == ARC_SOF_PIPELINE_DELAY))
        return 0;
    if (!e->ack_us || !e->epoch_us || e->ack_us > e->epoch_us || e->epoch_us > UINT64_MAX / 1000ULL)
        return 0;
    /* ACK must strictly precede the latched frame's exposure start (raw_ns).
     * N6b: Do NOT reject old ack_us (>2 s) because steady AE does not rewrite
     * unchanged sensor registers; guard against stale previous-session ring
     * slots via SOF epoch_us instead (refreshed every VFE SOF). */
    if (e->ack_us * 1000ULL >= raw_ns)
        return 0;
    const uint64_t epoch_ns = e->epoch_us * 1000ULL;
    if (epoch_ns < raw_ns) {
        if (raw_ns - epoch_ns > 2000000000ULL + 3ULL * et_ns)
            return 0;
    } else {
        if (epoch_ns - raw_ns > et_ns + 2000000000ULL)
            return 0;
    }
    if (!e->coarse_lines || e->coarse_lines > 65535u || e->integration_shift > 7u)
        return 0;
    if (e->digital_code < 256u || e->digital_code > (camera ? 511u : 4057u))
        return 0;
    if (camera ? (e->analog_code > 224u || (e->analog_code & 15u)) : (e->analog_code > 448u))
        return 0;

    /* Verify physically latched integration time within +/- 1 sensor line
     * using GCD-reduced exact uint64 arithmetic (overflow-free up to 32 s,
     * shift=7 on both ARM32 and x86_64 without __int128):
     *   rear IMX230:  LL=6024, VT=600 MHz     -> 600e6/1e9   = 3 / 5
     *   front Ducati: LL=2750, VT=168 MHz     -> 168e6/1e9   = 21 / 125
     *                 LL=2750, VT=99.84 MHz   -> 99.84e6/1e9 = 624 / 6250 */
    uint64_t eff_lines = (uint64_t)e->coarse_lines << e->integration_shift;
    int et_ok = 0;
    if (!camera) {
        const uint64_t step = 6024ULL * 5ULL;
        const uint64_t expected = step * eff_lines;
        const uint64_t actual = et_ns * 3ULL;
        const uint64_t diff = actual > expected ? actual - expected : expected - actual;
        et_ok = diff < step;
    } else {
        static const uint64_t vt_num[2] = {21ULL, 624ULL};
        static const uint64_t ns_den[2] = {125ULL, 6250ULL};
        for (int k = 0; k < 2; ++k) {
            const uint64_t step = 2750ULL * ns_den[k];
            const uint64_t expected = step * eff_lines;
            const uint64_t actual = et_ns * vt_num[k];
            const uint64_t diff = actual > expected ? actual - expected : expected - actual;
            if (diff < step) { et_ok = 1; break; }
        }
    }
    if (!et_ok)
        return 0;

    unsigned scale = camera ? 256u : 512u;
    unsigned divisor = scale - e->analog_code;
    if (out_ag_q8) *out_ag_q8 = camera ? (65536u / divisor) : ((131072u + divisor / 2u) / divisor);
    if (out_dg_q8) *out_dg_q8 = e->digital_code;
    return 1;
}

static inline int arc_sof_ack_read(unsigned camera, unsigned frame,
        uint64_t raw_ns, uint64_t et_ns, unsigned *out_ag_q8, unsigned *out_dg_q8)
{
    struct arc_sof_ack_entry e;
    int live = fb_read(camera, FB_SOF, FB_FRAME, frame, 0, &e, sizeof(e));
    if (live >= 0) return live && arc_sof_ack_match(&e, camera, frame, raw_ns, et_ns,
                                                  out_ag_q8, out_dg_q8);
    int fd = open(arc_sof_ack_path(camera), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return 0;
    struct stat st;
    off_t off = (off_t)(frame % ARC_SOF_ACK_SLOTS) * (off_t)sizeof(e);
    int ok = !fstat(fd, &st) && S_ISREG(st.st_mode) &&
             pread(fd, &e, sizeof(e), off) == (ssize_t)sizeof(e);
    close(fd);
    return ok && fb_legacy_current(camera, e.epoch_us) &&
           arc_sof_ack_match(&e, camera, frame, raw_ns, et_ns, out_ag_q8, out_dg_q8);
}

#ifdef __cplusplus
}
#endif

#endif
