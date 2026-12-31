/* Persistent Windows ARC worker IPC protocol, lifecycle control, and
 * CPU/GPU boost / memory / thermal policy for talkman-icarosd (N5/N5b, pkt 24).
 *
 * Opt-in behind persist.vendor.camera.talkman.re16.arcworker=1 (default 0).
 * Pure policy helpers in this header are unit-tested on the host with ASan/UBSan.
 */
#ifndef TALKMAN_ARC_WORKER_PROTOCOL_H
#define TALKMAN_ARC_WORKER_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "talkman_arc_face.h"

#define ARC_PREWARM_PROP         "persist.vendor.camera.talkman.re16.arcprewarm"
#define ARC_FEEDOPT_PROP         "persist.vendor.camera.talkman.re16.arcfeedopt"
#define ARC_WORKER_PROP          "persist.vendor.camera.talkman.re16.arcworker"
#define ARC_BOOST_STATE_PROP     "vendor.camera.talkman.arcboost"
#define ARC_WORKER_EXE           "/vendor/bin/talkman-icaros-worker"
#define ARC_WORKER_SOCKET_FMT    "/data/vendor/camera/windows-arc-worker-%u.sock"

#ifndef ARC_WORKER_MEMINFO_PATH
#define ARC_WORKER_MEMINFO_PATH  "/proc/meminfo"
#endif
#ifndef ARC_WORKER_THERMAL_DIR
#define ARC_WORKER_THERMAL_DIR   "/sys/class/thermal"
#endif
#ifndef ARC_WORKER_HWMON_DIR
#define ARC_WORKER_HWMON_DIR     "/sys/class/hwmon"
#endif

/* Resource, lease, boost, idle, and thermal guardrails (MSM8992, 3 GiB RAM,
 * thermal-engine-talkman.conf). */
enum {
    ARC_WORKER_REQUEST_MS       = 35000u,   /* shared warm + cold budget inside HAL's 40 s */
    ARC_WORKER_HEARTBEAT_US     = 60000000u,
    ARC_WORKER_IDLE_TIMEOUT_MS   = 60000u,   /* 60 s without camera activity -> shutdown */
    ARC_WORKER_LEASE_TIMEOUT_MS  = 180000u,  /* 3 min camera open lease -> auto-expire on crash/lost CLOSE */
    ARC_WORKER_BOOST_TIMEOUT_MS  = 45000u,   /* 45 s hard deadline per boost holder in parent daemon */
    ARC_WORKER_STOP_GRACE_MS     = 1500u,    /* 1.5 s SIGTERM grace before SIGKILL escalation */
    ARC_WORKER_WARMUP_TIMEOUT_MS = 10000u,   /* 10 s max wait for initial warm-up */
    ARC_WORKER_JOB_TIMEOUT_MS    = 30000u,   /* 30 s per still job */
    ARC_WORKER_MIN_AVAIL_MEM_KB  = 358400u,  /* 350 MiB MemAvailable floor (fail-closed) */
    ARC_WORKER_MAX_RSS_KB        = 393216u,  /* 384 MiB worker VmRSS post-job recycle */
    ARC_WORKER_MAX_THERMAL_MC    = 48000,    /* 48.0 C msm_therm (SKIN-CLUSTER1 step 1, fail-closed) */
    ARC_WORKER_MAX_LIVE_DRIFT_B  = 65536u,   /* 64 KiB max private_live_bytes growth per shot */
    ARC_BOOST_MAX_HOLDERS        = 8u,       /* max concurrent handler boost leases */
};

static inline uint32_t arc_remaining_ms(uint64_t deadline, uint64_t now, uint32_t cap)
{
    if (now >= deadline) return 0;
    return deadline - now < cap ? (uint32_t)(deadline - now) : cap;
}

/* Lifecycle datagram sent on the existing talkman_arc_hal_lsc abstract socket.
 * Distinct 24-byte size and magic prevent collision with 48-byte arc_frame and
 * 3544/3552-byte talkman_arc_hal_lsc packets. */
#define ARC_LIFECYCLE_MAGIC 0x43464C41u /* "ALFC" */

enum arc_lifecycle_event {
    ARC_LIFECYCLE_OPEN      = 1u,
    ARC_LIFECYCLE_CLOSE     = 2u,
    ARC_LIFECYCLE_HEARTBEAT = 6u, /* only renew an existing OPEN */
    ARC_LIFECYCLE_WARM      = 3u,
    ARC_LIFECYCLE_WARM_CROP = 7u, /* NOT 1:1 with Windows. Internal rear 5344x3008 only. */
    ARC_LIFECYCLE_BOOST_ACQ = 4u, /* internal handler -> parent daemon (authenticated by SCM_CREDENTIALS) */
    ARC_LIFECYCLE_BOOST_REL = 5u, /* internal handler -> parent daemon (authenticated by SCM_CREDENTIALS) */
};

struct arc_lifecycle_msg {
    uint32_t magic;
    uint32_t event;
    uint32_t camera;
    uint32_t flags;
    uint64_t time_us;
};

typedef char arc_lifecycle_size_check[sizeof(struct arc_lifecycle_msg) == 24 ? 1 : -1];

static inline int arc_lifecycle_valid(const struct arc_lifecycle_msg *m)
{
    return m && m->magic == ARC_LIFECYCLE_MAGIC &&
           (m->event == ARC_LIFECYCLE_OPEN ||
            m->event == ARC_LIFECYCLE_CLOSE ||
            m->event == ARC_LIFECYCLE_HEARTBEAT ||
            m->event == ARC_LIFECYCLE_WARM ||
            (m->event == ARC_LIFECYCLE_WARM_CROP && !m->camera) ||
            m->event == ARC_LIFECYCLE_BOOST_ACQ ||
            m->event == ARC_LIFECYCLE_BOOST_REL) &&
           m->camera <= 1u && m->flags == 0u;
}

/* Job request and reply exchanged over AF_UNIX SOCK_SEQPACKET between
 * talkman-icarosd handlers and the persistent talkman-icaros-worker process.
 *
 * ABI versioning (N6b):
 *  - v1 (ARC_WORKER_JOB_VERSION=1, 168 B struct arc_worker_job): exact N5/F11
 *    wire layout used whenever re16.arcwin1to1=0 and for SHUTDOWN.
 *  - v2 (ARC_WORKER_JOB_VERSION_V2=2, 184 B struct arc_worker_job_v2): v1
 *    prefix + 16 B N6 extension, sent ONLY when ARC_WFLAG_WIN1TO1 is active.
 *  - v3 (ARC_WORKER_JOB_VERSION_V3=3, 200 B struct arc_worker_job_v3): v2
 *    layout + 16 B face box (B01), sent ONLY with ARC_WFLAG_FACE_ROI. The N6
 *    fields are zero unless ARC_WFLAG_WIN1TO1 is also set. An older worker
 *    rejects the size (status 11, sequence 0) before it touches any fd.
 *  Worker accepts all three sizes via arc_worker_job_decode_any(). */
#define ARC_WORKER_JOB_MAGIC      0x4A4B5741u /* "AWKJ" */
#define ARC_WORKER_JOB_VERSION    1u
#define ARC_WORKER_JOB_VERSION_V2 2u
#define ARC_WORKER_JOB_VERSION_V3 3u
#define ARC_WORKER_STATUS_BAD_JOB 11u

enum arc_worker_flags {
    ARC_WFLAG_WIN_3A     = 1u << 0,
    ARC_WFLAG_ARC_INPUTS = 1u << 1,
    ARC_WFLAG_DIRECT_FD  = 1u << 2,
    ARC_WFLAG_HAS_LSC    = 1u << 3,
    ARC_WFLAG_KEEP_META  = 1u << 4,
    ARC_WFLAG_ARCDIAG    = 1u << 5,
    ARC_WFLAG_HAS_TEMP   = 1u << 6,
    ARC_WFLAG_PREWARM    = 1u << 9, /* v1, no fds, no reply */
    ARC_WFLAG_SHUTDOWN   = 1u << 7,
    ARC_WFLAG_WIN1TO1    = 1u << 8, /* N6: exact Windows ISOValue, FlashPower, EXIF bias/flash, orient */
    ARC_WFLAG_FACE_ROI   = 1u << 10, /* B01: v3 only */
};

enum arc_worker_win_flags {
    ARC_WINFLAG_FLASH  = 1u << 0,
    ARC_WINFLAG_BIAS   = 1u << 1,
    ARC_WINFLAG_ORIENT = 1u << 2,
};

struct arc_worker_job {
    uint32_t magic;
    uint32_t version;
    uint32_t sequence;
    uint32_t camera;
    uint32_t flags;
    uint32_t isp_q8;
    int32_t  sensor_temp;
    uint32_t reserved;
    uint64_t origin_us;
    char     work_dir[128];
};

struct arc_worker_job_v2 {
    struct arc_worker_job base;
    /* N6 extension (present only in v2 wire messages with ARC_WFLAG_WIN1TO1). */
    uint32_t win_iso_value;
    uint32_t exif_flash_mode;
    float    exif_exposure_bias;
    uint8_t  flash_power;
    uint8_t  orient_flip;
    uint8_t  orient_mirror;
    uint8_t  win_flags;
};

struct arc_worker_job_v3 {
    struct arc_worker_job_v2 v2;
    float face[4]; /* left, top, width, height: fractions of the RAW frame */
};

typedef char arc_worker_job_v3_size_check[sizeof(struct arc_worker_job_v3) == 200 ? 1 : -1];
typedef char arc_worker_job_v1_size_check[sizeof(struct arc_worker_job) == 168 ? 1 : -1];
typedef char arc_worker_job_v2_size_check[sizeof(struct arc_worker_job_v2) == 184 ? 1 : -1];

struct arc_worker_reply {
    uint32_t magic;
    uint32_t version;
    uint32_t sequence;
    uint32_t status;
    uint32_t output_bytes;
    uint32_t width;
    uint32_t height;
    uint32_t job_index;
    uint32_t compiles;
    uint32_t links;
    uint32_t rss_kb;
    uint32_t live_bytes;
    uint64_t setup_us;
    uint64_t feed_us;
    uint64_t reserve_us;
    uint64_t output_us;
    uint64_t total_us;
    uint64_t init_us;
};

/* The reply of a worker that could not decode the job: it was refused before any
 * fd was read or written (sequence 0), so the same job may be sent again. */
static inline int arc_worker_reply_is_bad_job(const struct arc_worker_reply *r, long received)
{
    return r && received == (long)sizeof(*r) && r->magic == ARC_WORKER_JOB_MAGIC &&
           r->status == ARC_WORKER_STATUS_BAD_JOB && r->sequence == 0u;
}

static inline int arc_worker_job_base_fields_valid(const struct arc_worker_job *j)
{
    if (j->flags & ARC_WFLAG_SHUTDOWN)
        return 1;
    if (j->camera > 1u || j->reserved != 0u)
        return 0;
    if (j->isp_q8 != 0u && (j->isp_q8 < 256u || j->isp_q8 > 65535u))
        return 0;
    if (j->work_dir[sizeof(j->work_dir) - 1] != '\0')
        return 0;
    return 1;
}

static inline int arc_worker_job_valid(const struct arc_worker_job *j)
{
    if (!j || j->magic != ARC_WORKER_JOB_MAGIC || j->version != ARC_WORKER_JOB_VERSION)
        return 0;
    if (!(j->flags & ARC_WFLAG_SHUTDOWN) && (j->flags & (ARC_WFLAG_WIN1TO1 | ARC_WFLAG_FACE_ROI)))
        return 0;
    return arc_worker_job_base_fields_valid(j);
}

static inline int arc_worker_job_v2_valid(const struct arc_worker_job_v2 *j)
{
    if (!j || j->base.magic != ARC_WORKER_JOB_MAGIC || j->base.version != ARC_WORKER_JOB_VERSION_V2)
        return 0;
    if (!arc_worker_job_base_fields_valid(&j->base))
        return 0;
    if (j->base.flags & ARC_WFLAG_SHUTDOWN)
        return 1;
    if (!(j->base.flags & ARC_WFLAG_WIN1TO1) || (j->base.flags & ARC_WFLAG_FACE_ROI))
        return 0;
    if (j->win_iso_value > 51200u || j->flash_power > 100u ||
        j->orient_flip > 1u || j->orient_mirror > 1u)
        return 0;
    return 1;
}

static inline int arc_worker_job_v3_valid(const struct arc_worker_job_v3 *j)
{
    if (!j || j->v2.base.magic != ARC_WORKER_JOB_MAGIC ||
        j->v2.base.version != ARC_WORKER_JOB_VERSION_V3)
        return 0;
    if ((j->v2.base.flags & (ARC_WFLAG_SHUTDOWN | ARC_WFLAG_PREWARM)) ||
        !(j->v2.base.flags & ARC_WFLAG_FACE_ROI) || !arc_worker_job_base_fields_valid(&j->v2.base))
        return 0;
    if (j->v2.base.flags & ARC_WFLAG_WIN1TO1) {
        if (j->v2.win_iso_value > 51200u || j->v2.flash_power > 100u ||
            j->v2.orient_flip > 1u || j->v2.orient_mirror > 1u)
            return 0;
    } else if (j->v2.win_iso_value || j->v2.exif_flash_mode || j->v2.flash_power ||
               j->v2.orient_flip || j->v2.orient_mirror || j->v2.win_flags) {
        return 0;
    }
    return talkman_arc_face_box_valid(j->face[0], j->face[1], j->face[2], j->face[3]);
}

/* Decodes either a v1 (168 B) or v2 (184 B) job message into a zeroed v2 struct.
 * Returns 1 if size, version, and fields are valid; 0 otherwise. */
static inline int arc_worker_job_decode(const void *buf, size_t len, struct arc_worker_job_v2 *out)
{
    if (!buf || !out)
        return 0;
    memset(out, 0, sizeof(*out));
    if (len == sizeof(struct arc_worker_job)) {
        memcpy(&out->base, buf, sizeof(struct arc_worker_job));
        return arc_worker_job_valid(&out->base);
    }
    if (len == sizeof(struct arc_worker_job_v2)) {
        memcpy(out, buf, sizeof(struct arc_worker_job_v2));
        return arc_worker_job_v2_valid(out);
    }
    return 0;
}

/* As above, plus v3 (200 B). v1 and v2 leave the face box zero. */
static inline int arc_worker_job_decode_any(const void *buf, size_t len, struct arc_worker_job_v3 *out)
{
    if (!buf || !out)
        return 0;
    memset(out, 0, sizeof(*out));
    if (len != sizeof(struct arc_worker_job_v3))
        return arc_worker_job_decode(buf, len, &out->v2);
    memcpy(out, buf, sizeof(struct arc_worker_job_v3));
    return arc_worker_job_v3_valid(out);
}

/* Turns a face job back into the job an older worker accepts; returns its size. */
static inline size_t arc_worker_job_drop_face(struct arc_worker_job_v3 *j)
{
    const int win = (j->v2.base.flags & ARC_WFLAG_WIN1TO1) != 0;
    j->v2.base.flags &= ~(uint32_t)ARC_WFLAG_FACE_ROI;
    j->v2.base.version = win ? ARC_WORKER_JOB_VERSION_V2 : ARC_WORKER_JOB_VERSION;
    memset(j->face, 0, sizeof(j->face));
    return win ? sizeof(struct arc_worker_job_v2) : sizeof(struct arc_worker_job);
}

static inline int arc_parse_kb_field(const char *text, const char *key, uint64_t *out_kb)
{
    if (!text || !key || !out_kb)
        return 0;
    const size_t klen = strlen(key);
    const char *p = text;
    while (*p) {
        if (!strncmp(p, key, klen)) {
            const char *v = p + klen;
            while (*v == ' ' || *v == '\t')
                v++;
            if (*v >= '0' && *v <= '9') {
                char *end = NULL;
                unsigned long long val = strtoull(v, &end, 10);
                if (end != v) {
                    *out_kb = (uint64_t)val;
                    return 1;
                }
            }
        }
        const char *nl = strchr(p, '\n');
        if (!nl)
            break;
        p = nl + 1;
    }
    return 0;
}

static inline int arc_parse_memavailable_kb(const char *meminfo_text, uint64_t *out_kb)
{
    return arc_parse_kb_field(meminfo_text, "MemAvailable:", out_kb);
}

/* W2: Linux 3.10.108 (talkman) has no "MemAvailable:" in /proc/meminfo (added in 3.14).
 * Estimate it exactly like 3.14 si_mem_available() from fields that DO exist in 3.10:
 *   avail  = MemFree - reserve
 *   pgcache = Active(file) + Inactive(file);  avail += pgcache - min(pgcache/2, low)
 *   avail += SReclaimable - min(SReclaimable/2, low)
 * reserve ~ min_free_kbytes, low = sum of zone "low" watermarks ~ min_free_kbytes*5/4.
 * Choice (documented): both come from ARC_MEM_310_* constants (phone: min_free_kbytes=6597,
 * auto-computed 4*sqrt(lowmem_kB)), NOT read at runtime: sepolicy lets camera/hal_camera/cameraserver
 * read only proc_meminfo (not /proc/zoneinfo nor /proc/sys/vm/min_free_kbytes), so reading them
 * would need a sepolicy rebuild + AVC noise; the terms are ~7-8 MB against hundreds of MB.
 * Fail-closed: MemFree / Active(file) / Inactive(file) must all be present, else returns 0. */
enum {
    ARC_MEM_310_RESERVE_KB = 6597u,
    ARC_MEM_310_LOW_KB     = 8246u,  /* 6597 * 5 / 4 */
};

static inline uint64_t arc_mem_min_u64(uint64_t a, uint64_t b) { return a < b ? a : b; }

static inline int arc_estimate_memavailable_310_kb(const char *meminfo_text, uint64_t *out_kb)
{
    uint64_t free_kb = 0, act_file = 0, inact_file = 0, srec = 0;
    if (!meminfo_text || !out_kb)
        return 0;
    if (!arc_parse_kb_field(meminfo_text, "MemFree:", &free_kb) ||
        !arc_parse_kb_field(meminfo_text, "Active(file):", &act_file) ||
        !arc_parse_kb_field(meminfo_text, "Inactive(file):", &inact_file))
        return 0;
    if (!arc_parse_kb_field(meminfo_text, "SReclaimable:", &srec))
        srec = 0; /* optional: absent => contributes nothing (conservative) */
    uint64_t avail = free_kb > ARC_MEM_310_RESERVE_KB ? free_kb - ARC_MEM_310_RESERVE_KB : 0;
    uint64_t pgcache = act_file + inact_file;
    avail += pgcache - arc_mem_min_u64(pgcache / 2u, ARC_MEM_310_LOW_KB);
    avail += srec - arc_mem_min_u64(srec / 2u, ARC_MEM_310_LOW_KB);
    *out_kb = avail;
    return 1;
}

/* Preferred reader: real MemAvailable when the kernel has it, else the 3.10 estimate.
 * *out_estimated = 1 when the estimate was used (log "source=estimated-3.10" once). */
static inline int arc_meminfo_available_kb(const char *meminfo_text, uint64_t *out_kb,
                                           int *out_estimated)
{
    if (out_estimated)
        *out_estimated = 0;
    if (arc_parse_memavailable_kb(meminfo_text, out_kb))
        return 1;
    if (arc_estimate_memavailable_310_kb(meminfo_text, out_kb)) {
        if (out_estimated)
            *out_estimated = 1;
        return 1;
    }
    return 0;
}

static inline int arc_parse_vmrss_kb(const char *status_text, uint64_t *out_kb)
{
    return arc_parse_kb_field(status_text, "VmRSS:", out_kb);
}

/* Parses msm_therm sysfs value:
 *  - thermal_zone/temp: plain millidegrees ("47500\n") or whole degrees ("47\n")
 *  - qpnp-vadc hwmon:   "Result:42 Raw:6a12\n" or "Result:42500 Raw:..."
 */
static inline int arc_parse_thermal_mc(const char *text, int32_t *out_mc)
{
    if (!text || !out_mc)
        return 0;
    while (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r')
        text++;
    if (!strncmp(text, "Result:", 7)) {
        text += 7;
        while (*text == ' ' || *text == '\t')
            text++;
    }
    if ((*text < '0' || *text > '9') && *text != '-' && *text != '+')
        return 0;
    char *end = NULL;
    long val = strtol(text, &end, 10);
    if (end == text)
        return 0;
    /* msm_therm reports millidegrees (~20000..115000); handle whole C (~-50..150) defensively. */
    if (val > -200 && val < 200)
        val *= 1000L;
    *out_mc = (int32_t)val;
    return 1;
}

/* Fail-closed thermal gate: returns 1 iff worker_prop == 1 AND sensor was
 * successfully read AND msm_therm_mc < 48000 mC. Unreadable sensor -> NO boost. */
static inline int arc_worker_should_boost(int worker_prop, int thermal_known, int32_t msm_therm_mc)
{
    if (worker_prop != 1)
        return 0;
    if (!thermal_known || msm_therm_mc >= ARC_WORKER_MAX_THERMAL_MC)
        return 0;
    return 1;
}

/* Fail-closed memory gate: MemAvailable must be readable AND >= 350 MiB.
 * If rss_known is set, VmRSS must also be <= 384 MiB. */
static inline int arc_worker_mem_allow_keep(int avail_known, uint64_t avail_kb,
                                            int rss_known, uint64_t rss_kb)
{
    if (!avail_known || avail_kb < ARC_WORKER_MIN_AVAIL_MEM_KB)
        return 0;
    if (rss_known && rss_kb > ARC_WORKER_MAX_RSS_KB)
        return 0;
    return 1;
}

static inline int arc_worker_is_idle_expired(uint64_t now_ms, uint64_t last_active_ms)
{
    if (now_ms <= last_active_ms)
        return 0;
    return (now_ms - last_active_ms) >= ARC_WORKER_IDLE_TIMEOUT_MS;
}

/* Camera open lease: expires after ARC_WORKER_LEASE_TIMEOUT_MS without OPEN/WARM/frame/job
 * so a crashed camera provider or lost CLOSE datagram cannot pin the worker forever. */
static inline int arc_worker_lease_active(uint64_t now_ms, uint64_t lease_ms)
{
    if (lease_ms == 0u)
        return 0;
    if (now_ms < lease_ms)
        return 1;
    return (now_ms - lease_ms) < ARC_WORKER_LEASE_TIMEOUT_MS;
}

/* Parent-owned boost refcount + per-holder deadline state machine (N5b #5).
 * Prevents stuck arcboost=1 after handler SIGKILL and prevents parallel
 * handlers from prematurely clearing each other's active boost. */
struct arc_boost_holder {
    int32_t  pid;
    uint64_t deadline_ms;
};

struct arc_boost_state {
    int active;
    uint32_t count;
    struct arc_boost_holder holders[ARC_BOOST_MAX_HOLDERS];
};

/* Returns +1 on 0->1 transition (caller sets arcboost=1), 0 otherwise. */
static inline int arc_boost_acquire(struct arc_boost_state *st, int32_t pid,
                                    uint64_t now_ms, int worker_prop,
                                    int thermal_known, int32_t therm_mc,
                                    int *out_granted)
{
    if (out_granted) *out_granted = 0;
    if (!st || pid <= 0)
        return 0;
    if (!arc_worker_should_boost(worker_prop, thermal_known, therm_mc))
        return 0;

    uint64_t deadline = now_ms + ARC_WORKER_BOOST_TIMEOUT_MS;
    for (uint32_t i = 0; i < st->count; i++) {
        if (st->holders[i].pid == pid) {
            st->holders[i].deadline_ms = deadline;
            if (out_granted) *out_granted = 1;
            if (!st->active) {
                st->active = 1;
                return 1;
            }
            return 0;
        }
    }
    /* Prune expired holders first if table is full. */
    if (st->count >= ARC_BOOST_MAX_HOLDERS) {
        uint32_t dst = 0;
        for (uint32_t i = 0; i < st->count; i++) {
            if (now_ms < st->holders[i].deadline_ms)
                st->holders[dst++] = st->holders[i];
        }
        st->count = dst;
    }
    if (st->count >= ARC_BOOST_MAX_HOLDERS)
        return 0;

    st->holders[st->count].pid = pid;
    st->holders[st->count].deadline_ms = deadline;
    st->count++;
    if (out_granted) *out_granted = 1;
    if (!st->active) {
        st->active = 1;
        return 1;
    }
    return 0;
}

/* Returns -1 on 1->0 transition (caller sets arcboost=0), 0 otherwise. */
static inline int arc_boost_release(struct arc_boost_state *st, int32_t pid)
{
    if (!st || pid <= 0)
        return 0;
    uint32_t dst = 0;
    for (uint32_t i = 0; i < st->count; i++) {
        if (st->holders[i].pid != pid)
            st->holders[dst++] = st->holders[i];
    }
    st->count = dst;
    if (st->active && st->count == 0u) {
        st->active = 0;
        return -1;
    }
    return 0;
}

/* Clears all holders. Returns -1 iff active transitioned 1->0. */
static inline int arc_boost_reset(struct arc_boost_state *st)
{
    if (!st)
        return 0;
    st->count = 0u;
    if (st->active) {
        st->active = 0;
        return -1;
    }
    return 0;
}

/* Expires overdue holders and drops boost if worker_prop becomes 0.
 * Returns -1 iff active transitioned 1->0. */
static inline int arc_boost_tick(struct arc_boost_state *st, uint64_t now_ms, int worker_prop)
{
    if (!st)
        return 0;
    if (worker_prop != 1)
        return arc_boost_reset(st);
    uint32_t dst = 0;
    for (uint32_t i = 0; i < st->count; i++) {
        if (now_ms < st->holders[i].deadline_ms)
            st->holders[dst++] = st->holders[i];
    }
    st->count = dst;
    if (st->active && st->count == 0u) {
        st->active = 0;
        return -1;
    }
    return 0;
}

#endif /* TALKMAN_ARC_WORKER_PROTOCOL_H */
