/* ARM32 interposition for the Clark builds listed below. No code-page edits. */
#define _GNU_SOURCE
#include "talkman_wineis_warp.h"
#include "talkman_wineis_re16.h"

#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <pthread.h>
#include <string.h>
#include <sys/system_properties.h>
#include <time.h>
#include "talkman_cpp_diag.h"
#include "talkman_cpp_asfds.h"

#define EXPORT __attribute__((visibility("default")))
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "TalkmanWineis", __VA_ARGS__)

enum {
    CAM_POSITION_BACK = 0,
    CAM_STREAM_TYPE_VIDEO = 4,
    IS_TYPE_EIS_2_0 = 4,
    MCT_DIS_UPDATE = 0x34,
    C2D_EIS2_PERSPECTIVE = 15,
    IS_EIS2_CONTEXT = 0x2b1b0,
    IS_VIDEO_IDENTITY = 0x2c9dc,
    IS_CAMERA_POSITION = 0x2c968,
    IS_VFE_WIDTH = 0x2c944,
    IS_VFE_HEIGHT = 0x2c948,
    IS_DIS_WIDTH = 0x2c94c,
    IS_DIS_HEIGHT = 0x2c950,
    IS_OUTPUT = 0x10,
    C2D_EVENT_MATRIX = 0x11c,
    C2D_EVENT_BUFFER = 0x18,
    GYRO_CAPACITY = 128
};

static const char stats_soname[] = "libmmcamera2_stats_modules.so";
static const char is_soname[] = "libmmcamera2_is.so";
static const char c2d_soname[] = "libmmcamera2_c2d_module.so";
static const char lens_soname[] = "libC2D2.so";
static const char cpp_soname[] = "libmmcamera2_cpp_module.so";
static const unsigned char stats_id[] = {
    0x0b,0xb3,0x7f,0x9c,0x43,0xec,0x9d,0x11,0x1b,0xd2,0x13,0x19,0x5e,0x28,0x05,0x43
};
static const unsigned char is_id[] = {
    0xb4,0xdc,0x38,0x40,0xa1,0x18,0xe2,0x21,0xee,0x68,0xbf,0x72,0xa6,0x26,0x90,0xe9
};
static const unsigned char c2d_id[] = {
    0x95,0xfa,0xf9,0xee,0xa1,0x0d,0x52,0x10,0xdc,0x9b,0x3d,0xe9,0x27,0x4a,0x03,0x1f
};
static const unsigned char lens_id[] = {
    0x27,0x30,0xcc,0xab,0x18,0x83,0x21,0x31,0xd2,0x13,0xc1,0xd0,0xe3,0xcd,0x85,0xd0
};
static const unsigned char cpp_id[] = {
    0xde,0x4d,0x3f,0xc5,0x9d,0x68,0xef,0x01,0x71,0x4b,0xb7,0x9d,0x1e,0x3c,0x7c,0xa1
};

typedef int (*eis_init_fn)(void *, const void *);
typedef int (*eis_process_fn)(void *, const void *, void *);
typedef int (*eis_deinit_fn)(void *);
typedef void (*poke_fn)(uint64_t, int32_t, int32_t, int32_t);
typedef int (*dis_update_fn)(void *, void *);
typedef void (*frame_info_fn)(void *, void *, void *);
typedef void *(*create_event_fn)(uint32_t, uint32_t, uint32_t, const void *,
                                 const void *, uint32_t, uint32_t, void *);

static eis_init_fn native_init;
static eis_process_fn native_process;
static eis_deinit_fn native_deinit;
static poke_fn native_poke;
static dis_update_fn native_update;
static create_event_fn native_create;
static frame_info_fn native_frame_info;
static bool stats_abi, c2d_abi, cpp_abi;
static pthread_once_t stats_once = PTHREAD_ONCE_INIT;
static pthread_once_t c2d_once = PTHREAD_ONCE_INIT;
static pthread_once_t cpp_once = PTHREAD_ONCE_INIT;

struct build_id_query {
    const char *name;
    const unsigned char *expected;
    bool match;
};

static int match_build_id(struct dl_phdr_info *info, size_t size, void *arg)
{
    (void)size;
    struct build_id_query *query = arg;
    const char *name = strrchr(info->dlpi_name, '/');
    if (strcmp(name ? name + 1 : info->dlpi_name, query->name) != 0) {
        return 0;
    }
    for (unsigned i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type != PT_NOTE) {
            continue;
        }
        const uint8_t *note = (const uint8_t *)(info->dlpi_addr + ph->p_vaddr);
        size_t remaining = ph->p_filesz;
        while (remaining >= sizeof(Elf32_Nhdr)) {
            Elf32_Nhdr hdr;
            memcpy(&hdr, note, sizeof(hdr));
            const size_t namesz = (hdr.n_namesz + 3u) & ~3u;
            const size_t descsz = (hdr.n_descsz + 3u) & ~3u;
            note += sizeof(hdr);
            remaining -= sizeof(hdr);
            if (namesz > remaining || descsz > remaining - namesz) {
                break;
            }
            if (hdr.n_type == NT_GNU_BUILD_ID && hdr.n_namesz == 4 &&
                hdr.n_descsz == 16 && !memcmp(note, "GNU", 4)) {
                query->match = !memcmp(note + namesz, query->expected, 16);
                return 1;
            }
            note += namesz + descsz;
            remaining -= namesz + descsz;
        }
    }
    return 1;
}

static bool check_build(const char *name, const unsigned char *expected)
{
    struct build_id_query query = {name, expected, false};
    dl_iterate_phdr(match_build_id, &query);
    return query.match;
}

static void resolve_stats(void)
{
    /* Retain the handles for the life of the daemon. RTLD_NOLOAD keeps the
     * order of the native module initialization, including the default path. */
    void *lib = dlopen(stats_soname, RTLD_NOW | RTLD_NOLOAD);
    native_init = (eis_init_fn)dlsym(lib ? lib : RTLD_NEXT, "eis2_initialize");
    native_process = (eis_process_fn)dlsym(lib ? lib : RTLD_NEXT, "eis2_process");
    native_deinit = (eis_deinit_fn)dlsym(lib ? lib : RTLD_NEXT, "eis2_deinitialize");
    void *is = dlopen(is_soname, RTLD_NOW | RTLD_NOLOAD);
    native_poke = (poke_fn)dlsym(is ? is : RTLD_NEXT, "poke_gyro_sample");
    stats_abi = native_init && native_process && native_deinit && native_poke &&
        check_build(stats_soname, stats_id) && check_build(is_soname, is_id);
}

static void resolve_c2d(void)
{
    void *lib = dlopen(c2d_soname, RTLD_NOW | RTLD_NOLOAD);
    native_update = (dis_update_fn)dlsym(lib ? lib : RTLD_NEXT,
                                      "c2d_module_handle_dis_update_event");
    native_create = (create_event_fn)dlsym(lib ? lib : RTLD_NEXT,
                                        "c2d_module_create_c2d_event");
    c2d_abi = native_update && native_create && check_build(c2d_soname, c2d_id);
}

static void resolve_cpp(void)
{
    void *lib = dlopen(cpp_soname, RTLD_NOW | RTLD_NOLOAD);
    native_frame_info = (frame_info_fn)dlsym(lib ? lib : RTLD_NEXT,
                                             "cpp_params_create_frame_info");
    cpp_abi = native_frame_info && check_build(cpp_soname, cpp_id);
}

static bool enabled(void)
{
    char value[PROP_VALUE_MAX];
    return __system_property_get("persist.camera.talkman.wineiswarp", value) == 1 &&
           value[0] == '1' &&
           __system_property_get("persist.camera.talkman.wineis", value) == 1 &&
           value[0] == '1';
}

static bool re16_eis_enabled(void)
{
    char value[PROP_VALUE_MAX] = {0};
    return __system_property_get(TALKMAN_RE16_EIS_PROPERTY, value) == 1 &&
           value[0] == '1';
}

static uint32_t word(const void *p, size_t offset)
{
    uint32_t value;
    memcpy(&value, (const uint8_t *)p + offset, sizeof(value));
    return value;
}

static uint64_t wide(const void *p, size_t offset)
{
    uint64_t value;
    memcpy(&value, (const uint8_t *)p + offset, sizeof(value));
    return value;
}

static const uint8_t *ptr(const void *p, size_t offset)
{
    return (const uint8_t *)(uintptr_t)word(p, offset);
}

static uint64_t now_ns(void)
{
    struct timespec ts;
    return clock_gettime(CLOCK_MONOTONIC, &ts) == 0 ?
           (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec : 0;
}

struct candidate {
    uint32_t identity, frame;
    uint64_t published_ns;
    bool dis_seen;
    wineis_geometry geometry;
    float clark[9], windows[9];
};

static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static const void *producer;
static pthread_t producer_thread;
static wineis_state model;
static wineis_geometry clark_geometry;
static uint64_t previous_sof, previous_3dr;
static bool session_re16_eis;
static wineis_sample gyro[GYRO_CAPACITY];
static unsigned gyro_count;
static struct candidate pending;

static void reset(const void *ctx)
{
    producer = ctx;
    previous_sof = 0;
    previous_3dr = 0;
    gyro_count = 0;
    pending = (struct candidate){0};
}

EXPORT int eis2_initialize(void *state, const void *config)
{
    pthread_once(&stats_once, resolve_stats);
    if (!native_init) {
        return -1;
    }
    const int rc = native_init(state, config);
    if (!state || !config || !enabled()) {
        return rc;
    }
    if (!stats_abi) {
        LOG("WINEISWARP_FALLBACK reason=stats_abi");
        return rc;
    }

    const uint8_t *port = (const uint8_t *)state - IS_EIS2_CONTEXT;
    if (word(port, IS_CAMERA_POSITION) != CAM_POSITION_BACK) {
        return rc;
    }
    const wineis_geometry geometry = {
        word(config, 0), word(config, 4), word(config, 8), word(config, 12)
    };
    bool re16_log = false;
    pthread_mutex_lock(&state_lock);
    reset(state);
    model.output_width = 0;
    session_re16_eis = false;
    if (!rc && wineis_warp_geometry(&geometry)) {
        producer_thread = pthread_self();
        session_re16_eis = re16_eis_enabled();
        re16_log = session_re16_eis;
        clark_geometry = geometry;
        wineis_init(&model, geometry.width, geometry.height,
                    geometry.input_width, geometry.height == 1080 ? 1188 : 792,
                    wineis_re16_virtual_margin(session_re16_eis));
    }
    pthread_mutex_unlock(&state_lock);
    LOG("WINEISWARP_GEOMETRY input=%ux%u output=%ux%u eligible=%d init=%d re16Eis=%d vm=%.3f",
        geometry.input_width, geometry.input_height, geometry.width, geometry.height,
        wineis_warp_geometry(&geometry), rc, re16_log ? 1 : 0,
        wineis_re16_virtual_margin(re16_log));
    return rc;
}

EXPORT int eis2_deinitialize(void *state)
{
    pthread_once(&stats_once, resolve_stats);
    pthread_mutex_lock(&state_lock);
    if (producer == state) {
        reset(NULL);
        model.output_width = 0;
    }
    pthread_mutex_unlock(&state_lock);
    return native_deinit ? native_deinit(state) : -1;
}

EXPORT void poke_gyro_sample(uint64_t us, int32_t x, int32_t y, int32_t z)
{
    pthread_once(&stats_once, resolve_stats);
    if (!native_poke) {
        return;
    }
    native_poke(us, x, y, z);
    if (!stats_abi || !enabled() || !us || us > UINT64_MAX / 1000) {
        return;
    }
    const uint64_t ns = us * 1000;
    pthread_mutex_lock(&state_lock);
    if (producer && model.output_width && pthread_equal(pthread_self(), producer_thread) &&
        (!gyro_count || ns > gyro[gyro_count - 1].ns)) {
        if (gyro_count == GYRO_CAPACITY) {
            memmove(gyro, gyro + 32, (GYRO_CAPACITY - 32) * sizeof(*gyro));
            gyro_count -= 32;
        }
        gyro[gyro_count++] = (wineis_sample){{x, y, z}, ns};
    }
    pthread_mutex_unlock(&state_lock);
}

static const char *make_candidate(const uint8_t *port, const void *state,
                                  const void *times, const void *output,
                                  uint32_t counter_before)
{
    const wineis_geometry geometry = clark_geometry;
    const uint32_t frame = word(output, 0);
    const uint32_t identity = word(port, IS_VIDEO_IDENTITY);
    const uint64_t sof = wide(times, 0), period = wide(times, 8);
    float exposure;
    memcpy(&exposure, (const uint8_t *)times + 16, sizeof(exposure));

    pending = (struct candidate){0};
    if (word(port, IS_DIS_WIDTH) != geometry.width ||
        word(port, IS_DIS_HEIGHT) != geometry.height ||
        word(port, IS_VFE_WIDTH) != geometry.input_width ||
        word(port, IS_VFE_HEIGHT) != geometry.input_height) {
        return "stats_geometry";
    }
    const bool re16 = session_re16_eis;
    if (!identity || !frame || !sof || sof > UINT64_MAX / 1000 - 100000 ||
        !wineis_re16_period_valid(period, re16)) {
        return "timing";
    }
    if (previous_sof && (sof <= previous_sof ||
                         sof - previous_sof > wineis_re16_max_sof_gap(period, re16))) {
        reset(state);
        wineis_init(&model, geometry.width, geometry.height,
                    geometry.input_width, geometry.height == 1080 ? 1188 : 792,
                    wineis_re16_virtual_margin(re16));
        return "clock_discontinuity";
    }
    previous_sof = sof;
    const uint32_t fps = wineis_re16_fps(period, re16);
    uint64_t bounds[4];
    if (wineis_bounds(sof * 1000, fps, exposure, previous_3dr, bounds) != WINEIS_OK) {
        return "timing";
    }
    previous_3dr = bounds[3];

    wineis_window rs, dr;
    if (!wineis_warp_window(gyro, gyro_count, bounds[0], bounds[1], &rs) ||
        !wineis_warp_window(gyro, gyro_count, bounds[2], bounds[3], &dr)) {
        return "gyro_window";
    }
    if (word(state, 0) != counter_before + 1) {
        return "clark_no_matrix";
    }
    wineis_result result;
    const int frame_rc = wineis_frame(&model, counter_before + 1, exposure, &rs, &dr, &result);
    if (frame_rc != WINEIS_OK || !wineis_re16_accept_result(frame_rc, result.held, re16) ||
        !wineis_c2d_matrix(&geometry, result.matrix, pending.windows)) {
        return "matrix";
    }

    LOG("WINEISWARP_READY identity=%#x frame=%u sofUs=%llu periodUs=%llu fps=%u rs=%u dr=%u held=%d re16=%d",
        identity, frame, (unsigned long long)sof, (unsigned long long)period,
        fps, rs.count, dr.count, result.held, re16 ? 1 : 0);
    pending.identity = identity;
    pending.frame = frame;
    pending.geometry = geometry;
    pending.published_ns = now_ns();
    memcpy(pending.clark, (const uint8_t *)output + 0x24, sizeof(pending.clark));
    return NULL;
}

EXPORT int eis2_process(void *state, const void *times, void *output)
{
    pthread_once(&stats_once, resolve_stats);
    if (!native_process) {
        return -1;
    }
    if (!stats_abi || !state || !times || !output || !enabled()) {
        return native_process(state, times, output);
    }

    const uint32_t counter = word(state, 0);
    const int rc = native_process(state, times, output);
    const uint8_t *port = (const uint8_t *)state - IS_EIS2_CONTEXT;
    if (output != port + IS_OUTPUT) {
        return rc;
    }
    pthread_mutex_lock(&state_lock);
    const char *reason = NULL;
    if (producer == state && model.output_width) {
        if (rc) {
            pending = (struct candidate){0};
            reason = "clark_status";
        } else {
            reason = make_candidate(port, state, times, output, counter);
        }
    }
    pthread_mutex_unlock(&state_lock);
    if (reason) {
        LOG("WINEISWARP_FALLBACK stage=stats frame=%u reason=%s", word(output, 0), reason);
    }
    return rc;
}

EXPORT int c2d_module_handle_dis_update_event(void *module, void *event)
{
    pthread_once(&c2d_once, resolve_c2d);
    if (!native_update) {
        return -1;
    }
    if (c2d_abi && event && enabled() && word(event, 0xc) == MCT_DIS_UPDATE) {
        const uint32_t id = word(event, 4);
        const uint8_t *data = ptr(event, 0x14);
        pthread_mutex_lock(&state_lock);
        if (id == pending.identity) {
            pending.dis_seen = data && word(data, 0) == id && word(data, 8) == 1 &&
                word(data, 0x30) == C2D_EIS2_PERSPECTIVE &&
                wineis_warp_fresh(id, word(data, 4), pending.published_ns,
                                  pending.identity, pending.frame, now_ns()) &&
                word(data, 0x3c) == pending.geometry.width &&
                word(data, 0x40) == pending.geometry.height &&
                !memcmp(data + 0xc, pending.clark, sizeof(pending.clark));
        }
        pthread_mutex_unlock(&state_lock);
    }
    /* In C2D the original call may synchronously release a held buffer. */
    return native_update(module, event);
}

EXPORT void *c2d_module_create_c2d_event(uint32_t seq, uint32_t index, uint32_t channel,
                                        const void *stream, const void *buffer,
                                        uint32_t identity, uint32_t divert, void *linked)
{
    pthread_once(&c2d_once, resolve_c2d);
    if (!native_create) {
        return NULL;
    }
    uint8_t *event = native_create(seq, index, channel, stream, buffer, identity, divert, linked);
    if (!c2d_abi || !event || !stream || !buffer || !enabled()) {
        return event;
    }

    const uint8_t *stream_info = ptr(stream, 0x4bc);
    if (!stream_info || word(stream_info, 4) != CAM_STREAM_TYPE_VIDEO ||
        word(stream_info, 0x8444) != IS_TYPE_EIS_2_0) {
        return event;
    }

    struct candidate match;
    const uint32_t frame = word(event, C2D_EVENT_BUFFER + 0x38);
    pthread_mutex_lock(&state_lock);
    match = pending;
    if (match.dis_seen && match.identity == identity && match.frame == frame) {
        pending = (struct candidate){0};
    }
    pthread_mutex_unlock(&state_lock);
    const wineis_geometry actual = {
        word(event, 0x28c), word(event, 0x290), word(event, 0x154), word(event, 0x158)
    };
    const char *reason = "identity_or_age";
    if (match.dis_seen && wineis_warp_fresh(identity, frame, match.published_ns,
                                            match.identity, match.frame, now_ns())) {
        reason = "geometry";
        const uint8_t *partner = ptr(stream, 0x4c0);
        if (!memcmp(&actual, &match.geometry, sizeof(actual)) &&
            word(event, 0xf0) == 0 && word(event, 0x108) == 1 &&
            word(event, 0x140) == C2D_EIS2_PERSPECTIVE &&
            (!partner || (word(partner, 0x1bc) <= actual.width &&
                          word(partner, 0x1c0) <= actual.height))) {
            reason = "native_matrix_or_consumer";
            if (!memcmp(event + C2D_EVENT_MATRIX, match.clark, sizeof(match.clark)) &&
                check_build(lens_soname, lens_id)) {
                memcpy(event + C2D_EVENT_MATRIX, match.windows, sizeof(match.windows));
                LOG("WINEISWARP_APPLY identity=%#x frame=%u input=%ux%u output=%ux%u",
                    identity, frame, actual.input_width, actual.input_height,
                    actual.width, actual.height);
                return event;
            }
        }
    }
    LOG("WINEISWARP_FALLBACK stage=c2d identity=%#x frame=%u reason=%s input=%ux%u output=%ux%u",
        identity, frame, reason, actual.input_width, actual.input_height,
        actual.width, actual.height);
    return event;
}

/* re16.asfds (default 0): see talkman_cpp_asfds.h. With the property unset the call is only
 * forwarded. */
EXPORT void cpp_params_create_frame_info(void *control, void *hw_params, void *frame_info)
{
    pthread_once(&cpp_once, resolve_cpp);
    if (!native_frame_info) {
        return;
    }
    native_frame_info(control, hw_params, frame_info);
    char value[PROP_VALUE_MAX] = {0};
    if (!hw_params || !frame_info ||
        __system_property_get("persist.vendor.camera.talkman.re16.asfds", value) != 1 ||
        value[0] != '1') {
        return;
    }
    static const char *const names[] = {
        "applied", "scale>=0.7", "no table in this build", "scale unknown", "other filter",
        "module build id"
    };
    float ratio = 0.f;
    const int result = cpp_abi ? (int)tkd_asfds_apply(hw_params, frame_info, &ratio) : 5;
    /* One line per outcome and process; the normal unscaled frame is not worth one. */
    static unsigned logged;
    if (result != TKD_ASFDS_NOT_SCALED &&
        !(__atomic_fetch_or(&logged, 1u << result, __ATOMIC_RELAXED) & (1u << result))) {
        LOG("RE16_ASFDS %s m_dsRatio=%.3f", names[result], (double)ratio);
    }
}
