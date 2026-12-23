/* talkman-icaros-worker: persistent Windows IARCEngine GPU worker (N5, pkt 24).
 *
 * Keeps one initialized IARCEngine instance alive for the active camera session,
 * matching Windows LumiaDeviceMFT/Icaros persistent engine semantics:
 *   1) IARCEngine::New (0x100b7964)
 *   2) CARCEngine::Initialize (0x100b7c98) with ThreadPriority=1,
 *      InitializeDevice=1, InitializeShaders=1 (compiles 30 shaders: 6 VS + 24 PS)
 *   3) SetTuning (0x100b7e0c) with owner CDCC + NVM
 *   4) CARCEngine::HasPipe("Analyzer_Gpu", 1) (0x100b7f4c, aInitPipe=1 -> pipe cache)
 *
 * Subsequent shots execute only BeginTask (0x100b8084) -> Feed (0x100b899c) ->
 * ReserveOutput (0x100b9098) -> FreeOutput (0x100b9390) -> EndTask (0x100b972c)
 * with 0 PE/CRT maps, 0 EGL inits, 0 shader compiles, and 0 GL program links
 * from shot #2 onward.
 *
 * Modes:
 *   Daemon: <icaros> <crt> <dcc> <nvm> <factory> --listen-fd N [--ready-fd M] [--camera C]
 *   Batch:  <icaros> <crt> <dcc> <nvm> <factory> --batch <outdir> <pkt1> [pkt2 ...]
 */
#define _GNU_SOURCE
#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PRIVATE_FAST_CRT 1
#define PRIVATE_D3D11 1
#define PRIVATE_D3D11_GLES 1
#define ORIGINAL_PRIVATE_GPU 1
#define PRIVATE_ICAROS_EMBEDDED
#define PRIVATE_FRONT_GUARD_PROBE 1
#define PRIVATE_ALLOCATION_HISTORY_CAPACITY 65536u
#define PRIVATE_ALLOCATION_DIAGNOSTICS 1
#define WIN_PRIVATE_HANDLE_HISTORY_CAPACITY 512u

static inline uint64_t worker_tick_us(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t))
        return 0;
    return (uint64_t)t.tv_sec * 1000000ULL + (uint64_t)t.tv_nsec / 1000ULL;
}

static uint64_t g_egl_us, g_compile_us, g_link_us;
static unsigned g_compile_n, g_link_n;

static int worker_feedopt, worker_warm;
static int shot_time, raw_fd, pbo_flush, program_cache;
static uint64_t read_end_us;
static uint8_t *reserve_packet, *reserve_base;
static size_t reserve_capacity;
/* W13: cameraserver cannot create a memfd, so the HAL passes an unlinked file
 * that cannot be sealed. Those jobs are read, so they keep the reservation. */
static int unsealable_seen;
static void reserve_job(unsigned camera)
{
    if (!getenv("W12_arcreserve") || reserve_base || (raw_fd && !unsealable_seen)) return;
    size_t n = 64 + (camera ? 2592u*1944 : 5344u*3744)*2;
    uint8_t *mem = malloc(n+31);
    if (!mem) return;
    // Keep a single pre-touched region. Offset 8 aligns the plane after header 56.
    reserve_packet = (uint8_t *)(((uintptr_t)mem+31)&~(uintptr_t)31) + 8;
    reserve_capacity = n-8;
    for (size_t i=0;i<reserve_capacity;i+=4096) ((volatile uint8_t *)reserve_packet)[i]=0;
    ((volatile uint8_t *)reserve_packet)[reserve_capacity-1]=0;
    reserve_base = mem;
}
/* Returns the job packet: a private mapping of a sealed memfd, otherwise a
 * heap (or reserved) copy. mapping stays MAP_FAILED for copies. */
static uint8_t *read_whole_fd(int fd, size_t *bytes);
static uint8_t *load_packet(int fd, unsigned camera, size_t *bytes, void **mapping)
{
    *mapping = MAP_FAILED;
    if (raw_fd) {
        // Freeze after the daemon has filled gains. No mutable aliases or SIGBUS on shrink.
        struct stat sb;
        if (fcntl(fd,F_ADD_SEALS,F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK)==0) {
            if (!fstat(fd,&sb) && sb.st_size>=56 && sb.st_size<=64000000) {
                *bytes = (size_t)sb.st_size;
                *mapping = mmap(NULL,*bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);
            }
        } else if (!unsealable_seen) {
            unsealable_seen = 1;
            reserve_job(camera);
        }
    }
    return *mapping==MAP_FAILED ? read_whole_fd(fd, bytes) : *mapping;
}
/* The original pipeline gets 32-byte aligned pixels. Borrow the packet only
 * when its plane (header + 56) already is; a page-aligned mapping is not. */
static int packet_borrowable(const uint8_t *packet, int direct)
{
    return (packet == reserve_packet || direct) && !((uintptr_t)(packet + 56) & 31);
}
static void release_job(void)
{
    free(reserve_base);
    reserve_base = reserve_packet = NULL;
    reserve_capacity = 0;
}
#include "test_icaros_math.c"
#include "talkman_arc_lsc_input.inc"
#include "talkman_arc_face_input.inc"
#include "talkman_arc_worker_protocol.h"
#include "talkman_arc_win1to1.h"

#define WLOG(...) __android_log_print(4, "TalkmanWindowsARC", __VA_ARGS__)
#define W8_AWB(w) ((((w) >> 24) == 0xE5u && (((w) >> 12) & 0xfu) >= 2u) ? (int)(((w) >> 12) & 0xfu) - 1 : -1)
#define W8_ISO(w) (W8_AWB(w) >= 0 ? (w) & 0x0fffu : (w) & 0xffffu)

typedef uintptr_t (*framework_f2)(uintptr_t, uintptr_t);
typedef uintptr_t (*framework_f7)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static volatile sig_atomic_t g_stop_requested;
static void on_stop_signal(int sig)
{
    (void)sig;
    g_stop_requested = 1;
}

static uint8_t *read_whole_path(const char *path, size_t *bytes)
{
    FILE *f = fopen(path, "rb");
    if (!f || fseek(f, 0, SEEK_END)) {
        if (f) fclose(f);
        return NULL;
    }
    long n = ftell(f);
    if (n <= 0 || n > 64000000 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return NULL;
    }
    uint8_t *p = malloc((size_t)n);
    if (!p || fread(p, (size_t)n, 1, f) != 1 || fclose(f)) {
        free(p);
        return NULL;
    }
    *bytes = (size_t)n;
    return p;
}

static uint8_t *read_whole_fd(int fd, size_t *bytes)
{
    struct stat st;
    if (fstat(fd, &st) || st.st_size < 56 || st.st_size > 64000000)
        return NULL;
    size_t n = (size_t)st.st_size;
    uint8_t *p = n <= reserve_capacity ? reserve_packet : malloc(n);
    if (!p)
        return NULL;
    size_t done = 0;
    while (done < n) {
        ssize_t k = pread(fd, p + done, n - done, (off_t)done);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0) {
            if (p != reserve_packet) free(p);
            return NULL;
        }
        done += (size_t)k;
    }
    *bytes = n;
    return p;
}

static int write_fd_all(int fd, const void *data, size_t bytes)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t done = 0;
    while (done < bytes) {
        ssize_t k = pwrite(fd, p + done, bytes - done, (off_t)done);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            return -1;
        done += (size_t)k;
    }
    return 0;
}

static uint32_t read_self_rss_kb(void)
{
    int fd = open("/proc/self/status", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    char buf[4096];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    uint64_t kb = 0;
    return arc_parse_vmrss_kb(buf, &kb) ? (uint32_t)kb : 0u;
}

struct worker_state {
    uintptr_t engine;
    uintptr_t tuning;
    uintptr_t factory;
    uint8_t *dcc;
    uint8_t *nvm;
    uint8_t *factory_data;
    uint32_t camera;
    uint32_t jobs_done;
    int prewarmed;
    uint64_t pe_us;
    uint64_t calib_us;
    uint64_t init_us;
    uint64_t init_egl_us;
    uint64_t init_compile_us;
    unsigned init_compiles;
    size_t baseline_live_bytes;
};

/* W9: observed DXBC ids in first-use order (W8 trace + W9 A).
 * All shader references and g_program cache accesses stay on the EGL thread. */
static const char *const analyzer_pairs[][2] = {
    {"fb9473f626064413", "50a4ae32b706b5d7"},
    {"fb9473f626064413", "f132c15af3334421"},
    {"fb9473f626064413", "8f90ae4cf31ca5c8"},
    {"8384730198210527", "3d89647486602f2a"},
    {"fb9473f626064413", "a86d29fa19ee8821"},
    {"fb9473f626064413", "f3591826dd41acd2"},
    {"fb9473f626064413", "73158c883fd78673"},
    {"fb9473f626064413", "89b0b244e3241888"},
    {"fb9473f626064413", "55424c067fc4ad9e"},
    {"fb9473f626064413", "29c1234f2ba4e09e"},
    {"fb9473f626064413", "631939c65ff8020f"},
    {"fb9473f626064413", "5c17c1be40f41240"},
    {"fb9473f626064413", "717434271ab1b772"},
    {"fb9473f626064413", "9b87debfb4bda9f8"},
    {"20927479d7298353", "24e6f5488bcb14c0"},
    {"fb9473f626064413", "ffe42b90991090fb"},
    {"a5873f05499c2e88", "9db1dab81fc9826a"},
    {"a5873f05499c2e88", "1bc8de15d5389ea2"},
    {"a5873f05499c2e88", "83613b916bdcf793"},
    {"a5873f05499c2e88", "77ad7c68b9339235"},
    {"a5873f05499c2e88", "469c498e1a218fa8"},
    {"fb9473f626064413", "040334f6aed64446"},
};

static struct gobj *worker_shader(const char *id, int kind)
{
    /* 8384730198210527 is compiled twice. Analyzer uses the later instance. */
    for (unsigned i = 64; i-- > 0;) {
        struct gobj *s = worker_shaders[i];
        if (s && s->kind == kind && !strcmp(s->shader->sha, id))
            return s;
    }
    return NULL;
}

static uintptr_t worker_link_pairs(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d,
                                   uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h)
{
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h;
    unsigned ready = 0;
    for (unsigned i = 0; i < sizeof(analyzer_pairs)/sizeof(analyzer_pairs[0]); ++i) {
        if (g_stop_requested) break;
        struct gobj *vs = worker_shader(analyzer_pairs[i][0], G_VS);
        struct gobj *ps = worker_shader(analyzer_pairs[i][1], G_PS);
        if (vs && ps && g_program(vs, ps)) ++ready;
    }
    return ready;
}

static void worker_prewarm(struct worker_state *ws)
{
    if (!worker_warm || ws->jobs_done || ws->prewarmed || g_stop_requested) return;
    ws->prewarmed = 1;
    unsigned before = g_link_n, rss = read_self_rss_kb();
    uint64_t start = worker_tick_us();
    unsigned ready = g_call(worker_link_pairs, 0,0,0,0,0,0,0,0);
    WLOG("RE16_ARC_PREWARM camera=%u ready=%u links=%u us=%llu rss_before_kb=%u rss_kb=%u stop=%d",
         ws->camera, ready, g_link_n - before, (unsigned long long)(worker_tick_us()-start),
         rss, read_self_rss_kb(), (int)g_stop_requested);
}

static int worker_init(struct worker_state *ws, const char *icaros_path,
                       const char *crt_path, const char *dcc_path,
                       const char *nvm_path, const char *factory_path,
                       uint32_t camera)
{
    memset(ws, 0, sizeof(*ws));
    ws->camera = camera;

    uint64_t t_pe = worker_tick_us();
    if (map_extra(icaros_path, ICAROS_BASE, ICAROS_SIZE, ICAROS_FNV) ||
        map_extra(crt_path, CRT_BASE, CRT_SIZE, CRT_FNV))
        return 66;
    for (unsigned i = 0; i < sizeof(extra_imports) / sizeof(extra_imports[0]); i++)
        *(uintptr_t *)extra_imports[i].slot = resolve_extra(extra_imports + i);
    protect_extra(ICAROS_BASE, ICAROS_SIZE, icaros_sections,
                  sizeof(icaros_sections) / sizeof(icaros_sections[0]));
    protect_extra(CRT_BASE, CRT_SIZE, crt_sections,
                  sizeof(crt_sections) / sizeof(crt_sections[0]));
    uint64_t t_mapped = worker_tick_us();
    ws->pe_us = t_mapped - t_pe;

    size_t dcc_bytes = 0, nvm_bytes = 0, factory_bytes = 0;
    ws->dcc = read_whole_path(dcc_path, &dcc_bytes);
    ws->nvm = read_whole_path(nvm_path, &nvm_bytes);
    if (!ws->dcc || !ws->nvm)
        return 67;
    ws->factory_data = read_whole_path(factory_path, &factory_bytes);
    ws->factory = FN(f0, 0x100bb7e0)();
    if (!ws->factory_data || !ws->factory)
        return 94;
    if (FN(f5, 0x100bc748)(ws->factory, (uintptr_t)ws->factory_data, factory_bytes, 0, 0))
        return 95;
    uint64_t t_calib = worker_tick_us();
    ws->calib_us = t_calib - t_mapped;

    if (FN(f1, 0x100b7964)((uintptr_t)&ws->engine) || !ws->engine)
        return 68;
    uintptr_t arc_config = FN(f0, 0x100bb7e0)();
    uintptr_t cfg = 0, gpu = 0;
    if (!arc_config)
        return 120;
    if (FN(f3, 0x100bba90)(arc_config, (uintptr_t)"Arc.Config", (uintptr_t)&cfg) || !cfg ||
        FN(f3, 0x100bfe0c)(cfg, (uintptr_t)"ThreadPriority", 1))
        return 121;
    if (FN(f3, 0x100bba90)(arc_config, (uintptr_t)"Arc.GpuAlgPipe", (uintptr_t)&gpu) || !gpu ||
        FN(f3, 0x100bfdb8)(gpu, (uintptr_t)"InitializeDevice", 1) ||
        FN(f3, 0x100bfdb8)(gpu, (uintptr_t)"InitializeShaders", 1))
        return 122;

    g_egl_us = 0;
    g_compile_us = 0;
    g_link_us = 0;
    g_compile_n = 0;
    g_link_n = 0;

    uint32_t status = FN(framework_f2, 0x100b7c98)(ws->engine, arc_config);
    if (status)
        return 69;

    ws->tuning = FN(f0, 0x100bfca0)();
    if (!ws->tuning)
        return 70;
    if (FN(f3, 0x100c034c)(ws->tuning, (uintptr_t)"CameraId", (uintptr_t)"private-original") ||
        FN(f5, 0x100c03ac)(ws->tuning, (uintptr_t)"CDCC", (uintptr_t)ws->dcc, dcc_bytes, 0x10000) ||
        FN(f5, 0x100c03ac)(ws->tuning, (uintptr_t)"NVM", (uintptr_t)ws->nvm, nvm_bytes, 0x20000) ||
        FN(f3, 0x100b7e0c)(ws->engine, ws->tuning, 0))
        return 71;

    /* Warm and cache the Analyzer_Gpu pipe (Windows LumiaDeviceMFT:0x10008f48 ->
     * Icaros:0x100b7f4c HasPipe("Analyzer_Gpu", aInitPipe=1)). */
    status = FN(f3, 0x100b7f4c)(ws->engine, (uintptr_t)"Analyzer_Gpu", 1);
    if (status)
        return 72;
    /* Also verify "Analyzer" lookup succeeds (0 compiles, cached). */
    status = FN(f3, 0x100b7f4c)(ws->engine, (uintptr_t)"Analyzer", 0);
    if (status)
        return 72;

    uint64_t t_ready = worker_tick_us();
    ws->init_us = t_ready - t_calib;
    ws->init_egl_us = g_egl_us;
    ws->init_compile_us = g_compile_us;
    ws->init_compiles = g_compile_n;
    ws->baseline_live_bytes = private_live_bytes;

    WLOG("RE16_ARC_WORKER_READY camera=%u pe_us=%llu calib_us=%llu init_us=%llu "
         "egl_us=%llu compile_us=%llu compiles=%u live_bytes=%u rss_kb=%u",
         camera, (unsigned long long)ws->pe_us, (unsigned long long)ws->calib_us,
         (unsigned long long)ws->init_us, (unsigned long long)ws->init_egl_us,
         (unsigned long long)ws->init_compile_us, ws->init_compiles,
         (unsigned)ws->baseline_live_bytes, read_self_rss_kb());
    printf("RE16_ARC_WORKER_READY camera=%u pe_us=%llu calib_us=%llu init_us=%llu "
           "egl_us=%llu compile_us=%llu compiles=%u live_bytes=%u rss_kb=%u\n",
           camera, (unsigned long long)ws->pe_us, (unsigned long long)ws->calib_us,
           (unsigned long long)ws->init_us, (unsigned long long)ws->init_egl_us,
           (unsigned long long)ws->init_compile_us, ws->init_compiles,
           (unsigned)ws->baseline_live_bytes, read_self_rss_kb());
    return 0;
}

static void worker_shutdown(struct worker_state *ws)
{
    if (ws->engine)
        FN(f1, 0x100a55dc)((uintptr_t)&ws->engine);
    if (ws->tuning)
        FN(f1, 0x100bfcb0)((uintptr_t)&ws->tuning);
    if (ws->factory)
        FN(f1, 0x100bb7f0)((uintptr_t)&ws->factory);
    free(ws->dcc);
    free(ws->nvm);
    free(ws->factory_data);
    memset(ws, 0, sizeof(*ws));
}

struct run_job_args {
    uint32_t sequence;
    uint32_t flags;
    uint32_t isp_q8;
    int32_t sensor_temp;
    uint64_t origin_us;
    const char *work_dir;
    uint8_t *packet;
    size_t packet_bytes;
    int direct_raw;
    int output_fd;
    int lsc_fd;
    uint32_t win_iso_value;
    uint32_t exif_flash_mode;
    float exif_exposure_bias;
    uint8_t flash_power;
    uint8_t orient_flip;
    uint8_t orient_mirror;
    uint8_t win_flags;
    float face[4]; /* valid with ARC_WFLAG_FACE_ROI */
};

static int worker_run_job(struct worker_state *ws, const struct run_job_args *arg,
                          struct arc_worker_reply *rep)
{
    memset(rep, 0, sizeof(*rep));
    rep->magic = ARC_WORKER_JOB_MAGIC;
    rep->version = (arg->flags & ARC_WFLAG_WIN1TO1)
        ? ARC_WORKER_JOB_VERSION_V2 : ARC_WORKER_JOB_VERSION;
    rep->sequence = arg->sequence;
    rep->init_us = ws->init_us;

    uint64_t t_start = worker_tick_us();
    unsigned c_before = g_compile_n;
    unsigned l_before = g_link_n;
    uint64_t compile_us_before = g_compile_us;
    uint64_t link_us_before = g_link_us;

    if (!arg->packet || arg->packet_bytes < 56) {
        rep->status = 100;
        return 100;
    }
    const uint32_t *h = (const uint32_t *)arg->packet;
    uint64_t timestamp = 0;
    memcpy(&timestamp, arg->packet + 40, 8);
    if (h[0] != 0x5741524cu || h[1] != 2 || h[2] < 512 || h[3] < 512 ||
        h[2] > 8192 || h[3] > 8192 || h[4] < h[2] * 2 || (h[4] & 1) ||
        h[5] < 8 || h[5] > 16 || h[6] < 1 || h[6] > 4 || !h[7] || !timestamp ||
        h[12] < 256 || h[12] > 65535 || h[13] < 256 || h[13] > 65535 ||
        (uint64_t)h[4] * h[3] != h[9] || (uint64_t)h[9] + 56 != arg->packet_bytes) {
        rep->status = 101;
        return 101;
    }

    const unsigned width = h[2], height = h[3], stride = h[4], bits = h[5], bayer = h[6];
    const size_t bytes = (size_t)stride * height;
    int rc = 0;

    uintptr_t pool = ((f1)*(uintptr_t *)(*(uintptr_t *)ws->factory + 0x38))(ws->factory);
    uintptr_t image = 0, task_cfg = 0;
    uint16_t *raw = NULL;
    float lsc_planes[4][ARC_LSC_POINTS];
    uint32_t priorities[1] = {0};
    uint32_t bracket[13] = {0};
    bracket[3] = 1;
    bracket[4] = (uintptr_t)priorities;

    if (!pool || FN(f3, 0x100bba90)(pool, (uintptr_t)"Image", (uintptr_t)&image) ||
        FN(f3, 0x100bba90)(pool, (uintptr_t)"Arc.Task", (uintptr_t)&task_cfg)) {
        rc = 73;
        goto cleanup_pool;
    }
    if (FN(f5, 0x101e13bc)(task_cfg, 8u, 1u, 0u, (uintptr_t)bracket)) {
        rc = 74;
        goto cleanup_pool;
    }
    if ((arg->flags & ARC_WFLAG_WIN_3A) != 0) {
        uintptr_t config = 0;
        if (FN(f3, 0x100bba90)(pool, (uintptr_t)"Arc.Run3AAndLSCA", (uintptr_t)&config) || !config ||
            FN(f3, 0x100bfdb8)(config, (uintptr_t)"Awb.Enable", 1) ||
            FN(f3, 0x100bfdb8)(config, (uintptr_t)"Lsca.Enable", 1) ||
            FN(f3, 0x100bfe0c)(task_cfg, (uintptr_t)"Run3AAndLSCA.GlobalContrastMode", 0)) {
            rc = 137;
            goto cleanup_pool;
        }
        WLOG("RE16_ARC_WIN_3A awb=1 lsca=1 contrastMode=0");
    }

    {
        const uint32_t w8 = h[8];
        if ((w8 >> 24) == 0xE5u) {
            typedef uintptr_t __attribute__((pcs("aapcs-vfp"))) (*fsetr32)(uintptr_t, uintptr_t, float);
            float ev = (float)(int8_t)((w8 >> 16) & 0xffu) / 6.0f;
            if (FN(fsetr32, 0x100bfebc)(task_cfg, (uintptr_t)"Settings.EvShift", ev)) {
                rc = 125;
                goto cleanup_pool;
            }
            int awb = W8_AWB(w8);
            if (awb >= 1 && FN(f3, 0x100bfe0c)(task_cfg, (uintptr_t)"Settings.AwbMode", (uintptr_t)awb)) {
                rc = 131;
                goto cleanup_pool;
            }
        }
    }

    {
        const char *ce = getenv("TALKMAN_ARC_COMPLEXITY");
        unsigned level = ce ? (unsigned)atoi(ce) : 30u;
        if (FN(f3, 0x100bfe0c)(task_cfg, (uintptr_t)"ProcessingComplexityLevel", level) ||
            FN(f3, 0x100bfdb8)(task_cfg, (uintptr_t)"UseGpuAcceleration", 1)) {
            rc = 123;
            goto cleanup_pool;
        }
    }

    {
        const char *keys[] = {"Width", "Height", "Stride", "BitDepth", "BayerOrder", "R.AEC.ExposureTimeUs"};
        uint32_t values[] = {width, height, stride, bits, bayer, h[7]};
        for (unsigned i = 0; i < 6; i++) {
            if (FN(f3, 0x100bfe80)(image, (uintptr_t)keys[i], values[i])) {
                rc = 75;
                goto cleanup_pool;
            }
        }
    }
    if (FN(f3, 0x100c034c)(image, (uintptr_t)"CameraId", (uintptr_t)"private-original") ||
        FN(f3, 0x100bfe64)(image, (uintptr_t)"R.AEC.AnalogGain", h[12]) ||
        FN(f3, 0x100bfe64)(image, (uintptr_t)"R.AEC.DigitalGainSensor", h[13])) {
        rc = 76;
        goto cleanup_pool;
    }
    if ((arg->flags & ARC_WFLAG_HAS_TEMP) && arg->sensor_temp > -128 && arg->sensor_temp <= 127) {
        if (FN(f3, 0x100bfe0c)(image, (uintptr_t)"NIPA.SensorTemperature", (uintptr_t)arg->sensor_temp)) {
            rc = 130;
            goto cleanup_pool;
        }
    }
    if (arg->flags & ARC_WFLAG_ARC_INPUTS) {
        unsigned isp = (arg->isp_q8 >= 256 && arg->isp_q8 <= 65535) ? arg->isp_q8 : 256u;
        const int win1to1 = (arg->flags & ARC_WFLAG_WIN1TO1) != 0;
        const uint32_t iso_val = (win1to1 && arg->win_iso_value) ? arg->win_iso_value : W8_ISO(h[8]);
        const int8_t flash_pwr = (win1to1 && (arg->win_flags & ARC_WINFLAG_FLASH))
                                     ? (int8_t)arg->flash_power : 0;
        if ((iso_val && FN(f3, 0x100bfe0c)(image, (uintptr_t)"R.AEC.ISOValue", iso_val)) ||
            FN(f3, 0x100bfdf0)(image, (uintptr_t)"R.AEC.Aperture", width == 5344 ? 190 : 240) ||
            FN(f3, 0x100bfe64)(image, (uintptr_t)"R.AEC.DigitalGainISPPreStats", isp) ||
            FN(f3, 0x100bfe48)(image, (uintptr_t)"R.AEC.FlashPower", (uintptr_t)(intptr_t)flash_pwr)) {
            rc = 126;
            goto cleanup_pool;
        }
        if (win1to1) {
            typedef uintptr_t __attribute__((pcs("aapcs-vfp"))) (*fsetr32)(uintptr_t, uintptr_t, float);
            if ((arg->win_flags & ARC_WINFLAG_FLASH) &&
                FN(f3, 0x100bfe80)(image, (uintptr_t)"Exif.FlashMode", arg->exif_flash_mode)) {
                rc = 138;
                goto cleanup_pool;
            }
            if ((arg->win_flags & ARC_WINFLAG_BIAS) &&
                FN(fsetr32, 0x100bfebc)(image, (uintptr_t)"Exif.ExposureBias", arg->exif_exposure_bias)) {
                rc = 139;
                goto cleanup_pool;
            }
            if ((arg->win_flags & ARC_WINFLAG_ORIENT) &&
                (FN(f3, 0x100bfdb8)(image, (uintptr_t)"SensorOrientation.Flip", arg->orient_flip ? 1 : 0) ||
                 FN(f3, 0x100bfdb8)(image, (uintptr_t)"SensorOrientation.Mirror", arg->orient_mirror ? 1 : 0))) {
                rc = 140;
                goto cleanup_pool;
            }
            WLOG("RE16_ARC_WIN1TO1_WORKER camera=%u iso=%u flash=%d exif_flash=%u bias=%.2f orient=%u/%u",
                 width == 5344 ? 0u : 1u, iso_val, (int)flash_pwr, arg->exif_flash_mode,
                 (double)arg->exif_exposure_bias, arg->orient_flip, arg->orient_mirror);
        }
    }

    if (arg->flags & ARC_WFLAG_FACE_ROI) {
        const int failed = arc_face_apply(image, arg->face, FN(arc_face_set_i32, 0x100bfe0c),
                                          FN(arc_face_set_r32, 0x100bfebc));
        WLOG("RE16_ARC_FACE_WORKER seq=%u roi=%.6f,%.6f,%.6f,%.6f stash=%s", arg->sequence,
             (double)arg->face[0], (double)arg->face[1], (double)arg->face[2], (double)arg->face[3],
             failed ? "refused" : "written");
    }

    {
        const int front_lsc = (width == 2592 && height == 1944 && bayer == 1 && (arg->flags & ARC_WFLAG_WIN_3A));
        if (arg->lsc_fd >= 0 && ((width == 5344 && height == 3744) || front_lsc)) {
            if (arc_read_lsc(arg->lsc_fd, lsc_planes)) {
                const struct arc_lsc_grid lsc = {
                    .width = ARC_LSC_WIDTH, .height = ARC_LSC_HEIGHT, .valid = 1,
                    .red = lsc_planes[0],
                    .green_red = lsc_planes[front_lsc ? 1 : 2],
                    .blue = lsc_planes[3],
                    .green_blue = lsc_planes[front_lsc ? 2 : 1],
                };
                if (FN(framework_f2, 0x101e12c0)(image, (uintptr_t)&lsc)) {
                    rc = 136;
                    goto cleanup_pool;
                }
                WLOG("RE16_ARC_LSC input=Camera2 width=17 height=13 camera=%d", front_lsc);
            }
        }
    }

    const int borrowed = packet_borrowable(arg->packet, arg->direct_raw);
    raw = borrowed ? (uint16_t *)(arg->packet+56) : private_aligned_malloc(bytes, 32);
    if (!raw) {
        rc = 77;
        goto cleanup_pool;
    }
    if (!borrowed) memcpy(raw, arg->packet + 56, bytes);

    uint8_t task[0xa70];
    memset(task, 0xa5, sizeof(task));
    uint32_t st = FN(f3, 0x100b8084)(ws->engine, (uintptr_t)task, pool);
    if (st) {
        rc = 78;
        goto cleanup_raw;
    }

    read_end_us = 0;
    uint64_t t_feed = worker_tick_us();
    if (shot_time) WLOG("RE16_SHOT_TIME stage=feed_begin us=%llu seq=%u borrowed=%d",
                        (unsigned long long)t_feed,arg->sequence,borrowed);
    st = FN(framework_f7, 0x100b899c)(ws->engine, (uintptr_t)task, (uintptr_t)raw, bytes, 6, pool, 1);
    uint64_t t_fed = worker_tick_us();
    if (shot_time) {
        if (read_end_us) WLOG("RE16_SHOT_TIME stage=read_end us=%llu seq=%u",
                              (unsigned long long)read_end_us,arg->sequence);
        WLOG("RE16_SHOT_TIME stage=feed_end us=%llu seq=%u",(unsigned long long)t_fed,arg->sequence);
    }

    uint32_t count = *(uint32_t *)(task + 12);
    for (unsigned j = 0xa60; j < sizeof(task); j++) {
        if (task[j] != 0xa5) {
            rc = 79;
            goto cleanup_task;
        }
    }
    if (count > 20) {
        rc = 80;
        goto cleanup_task;
    }

    unsigned written_outputs = 0;
    uint64_t t_out_start = t_fed;
    uint64_t t_out_end = t_fed;
    if (!st) {
        for (unsigned i = 0; i < count; i++) {
            const uint32_t *desc = (const uint32_t *)(task + 0x10 + i * 0x84);
            uintptr_t data = 0, metadata = 0;
            if (desc[0] == 4)
                continue;
            if (desc[0] != 2) {
                rc = 90;
                goto cleanup_task;
            }
            uint32_t reserve = FN(f5, 0x100b9098)(ws->engine, (uintptr_t)task, i,
                                                  (uintptr_t)&data, (uintptr_t)&metadata);
            if (reserve) {
                rc = 81;
                goto cleanup_task;
            }
            size_t output_bytes = FN(f1, 0x100c488c)((uintptr_t)(desc + 1));
            if (!data || !output_bytes || output_bytes > 64000000) {
                FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                rc = 82;
                goto cleanup_task;
            }
            t_out_start = worker_tick_us();
            if ((arg->flags & ARC_WFLAG_DIRECT_FD) && arg->output_fd >= 0 && i == 0) {
                if (write_fd_all(arg->output_fd, (const void *)data, output_bytes)) {
                    FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                    rc = 83;
                    goto cleanup_task;
                }
            } else if (arg->work_dir && arg->work_dir[0]) {
                char path[220];
                snprintf(path, sizeof(path), "%s/frame0-output%u.bin", arg->work_dir, i);
                FILE *f = fopen(path, "wb");
                if (!f || fwrite((const void *)data, output_bytes, 1, f) != 1 || fclose(f)) {
                    FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                    rc = 83;
                    goto cleanup_task;
                }
            }
            t_out_end = worker_tick_us();
            rep->output_bytes = (uint32_t)output_bytes;
            rep->width = desc[3];
            rep->height = desc[4];

            if ((arg->flags & ARC_WFLAG_KEEP_META) && arg->work_dir && arg->work_dir[0]) {
                if (!metadata || *(uintptr_t *)metadata != 0x102d7b98u) {
                    FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                    rc = 103;
                    goto cleanup_task;
                }
                uint32_t metadata_size = FN(f1, 0x100bc090)(metadata);
                uint32_t metadata_count = FN(f1, 0x1006fca0)(metadata);
                if (!metadata_size || metadata_size > 4000000 || !metadata_count) {
                    FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                    rc = 104;
                    goto cleanup_task;
                }
                uint8_t *encoded = private_guarded_calloc(1, metadata_size);
                if (!encoded) {
                    FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                    rc = 105;
                    goto cleanup_task;
                }
                if (FN(f5, 0x100bc434)(metadata, (uintptr_t)encoded, metadata_size, 0, 0)) {
                    private_guarded_free(encoded);
                    FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                    rc = 106;
                    goto cleanup_task;
                }
                char mpath[220];
                snprintf(mpath, sizeof(mpath), "%s/frame0-output%u-metadata.kurre", arg->work_dir, i);
                FILE *mf = fopen(mpath, "wb");
                if (!mf || fwrite(encoded, metadata_size, 1, mf) != 1 || fclose(mf)) {
                    private_guarded_free(encoded);
                    FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i);
                    rc = 107;
                    goto cleanup_task;
                }
                private_guarded_free(encoded);
            }

            printf("ORIGINAL_WHOLE_HDR_PIXELS job=%u bytes=%u fnv=%08x\n",
                   ws->jobs_done + 1, (unsigned)output_bytes, fnv((const void *)data, output_bytes));
            written_outputs++;
            if (FN(f3, 0x100b9390)(ws->engine, (uintptr_t)task, i)) {
                rc = 84;
                goto cleanup_task;
            }
        }
    }

cleanup_task:
    {
        int complete = task[8] != 0;
        uint32_t ended = FN(framework_f2, 0x100b972c)(ws->engine, (uintptr_t)task);
        if (!rc) {
            if (st) rc = 88;
            else if (ended) rc = 89;
            else if (!complete || !written_outputs) rc = 91;
        }
    }

cleanup_raw:
    if (raw && !borrowed)
        private_guarded_free(raw);

cleanup_pool:
    if (pool)
        FN(f1, 0x100bb7f0)((uintptr_t)&pool);

    uint64_t t_end = worker_tick_us();
    ws->jobs_done++;
    rep->status = (uint32_t)rc;
    rep->job_index = ws->jobs_done;
    rep->compiles = g_compile_n - c_before;
    rep->links = g_link_n - l_before;
    rep->rss_kb = read_self_rss_kb();
    rep->live_bytes = (uint32_t)private_live_bytes;
    rep->setup_us = (rc == 0) ? (t_feed - t_start) : 0;
    rep->feed_us = (rc == 0) ? (t_fed - t_feed) : 0;
    rep->reserve_us = (rc == 0) ? (t_out_start - t_fed) : 0;
    rep->output_us = (rc == 0) ? (t_out_end - t_out_start) : 0;
    rep->total_us = t_end - t_start;

    if (arg->flags & ARC_WFLAG_ARCDIAG) {
        uint64_t start_us = (arg->origin_us && t_start >= arg->origin_us) ? (t_start - arg->origin_us) : 0;
        WLOG("RE16_ARC_TIME start_us=%llu pe_us=0 calib_us=0 init_us=0 egl_us=0 "
             "compile_us=%llu link_us=%llu compiles=%u links=%u setup_us=%llu "
             "feed_us=%llu reserve_us=%llu output_us=%llu direct=%d warm=1 job=%u rss_kb=%u live_bytes=%u",
             (unsigned long long)start_us,
             (unsigned long long)(g_compile_us - compile_us_before),
             (unsigned long long)(g_link_us - link_us_before),
             rep->compiles, rep->links,
             (unsigned long long)rep->setup_us,
             (unsigned long long)rep->feed_us,
             (unsigned long long)rep->reserve_us,
             (unsigned long long)rep->output_us,
             (arg->flags & ARC_WFLAG_DIRECT_FD) ? 1 : 0,
             rep->job_index, rep->rss_kb, rep->live_bytes);
    }
    return rc;
}

static int run_daemon_loop(struct worker_state *ws, int listen_fd)
{
    while (!g_stop_requested) {
        struct pollfd pfd = {.fd = listen_fd, .events = POLLIN, .revents = 0};
        int pr = poll(&pfd, 1, 5000);
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (pr == 0)
            continue;
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
            break;

        int client = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
        if (client < 0) {
            if (errno == EINTR)
                continue;
            continue;
        }
        struct timeval tv = {5, 0};
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        struct arc_worker_job_v3 raw_job;
        struct arc_worker_job_v3 job3;
        memset(&raw_job, 0, sizeof(raw_job));
        char control[CMSG_SPACE(3 * sizeof(int))];
        struct iovec iov = {&raw_job, sizeof(raw_job)};
        struct msghdr m = {
            .msg_iov = &iov, .msg_iovlen = 1,
            .msg_control = control, .msg_controllen = sizeof(control),
        };
        ssize_t n = recvmsg(client, &m, MSG_CMSG_CLOEXEC);
        int fds[3] = {-1, -1, -1};
        unsigned nfd = 0;
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS &&
                c->cmsg_len >= CMSG_LEN(sizeof(int)) && c->cmsg_len <= CMSG_LEN(3 * sizeof(int))) {
                nfd = (unsigned)((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
                memcpy(fds, CMSG_DATA(c), nfd * sizeof(int));
            }
        }

        const int job_ok = n > 0 && !(m.msg_flags & MSG_TRUNC) &&
                           arc_worker_job_decode_any(&raw_job, (size_t)n, &job3);
        const struct arc_worker_job_v2 job = job_ok ? job3.v2 : (struct arc_worker_job_v2){0};

        struct arc_worker_reply rep;
        memset(&rep, 0, sizeof(rep));
        rep.magic = ARC_WORKER_JOB_MAGIC;
        rep.version = job_ok ? job.base.version : ARC_WORKER_JOB_VERSION;
        rep.sequence = job_ok ? job.base.sequence : 0u;

        if (!job_ok) {
            rep.status = 11;
            send(client, &rep, sizeof(rep), MSG_NOSIGNAL);
            for (unsigned i = 0; i < nfd; i++) if (fds[i] >= 0) close(fds[i]);
            close(client);
            continue;
        }
        if (job.base.flags == ARC_WFLAG_PREWARM && !nfd && job.base.camera == ws->camera) {
            close(client);
            worker_prewarm(ws);
            continue;
        }
        if (job.base.flags & ARC_WFLAG_SHUTDOWN) {
            rep.status = 0;
            rep.job_index = ws->jobs_done;
            rep.rss_kb = read_self_rss_kb();
            rep.live_bytes = (uint32_t)private_live_bytes;
            send(client, &rep, sizeof(rep), MSG_NOSIGNAL);
            for (unsigned i = 0; i < nfd; i++) if (fds[i] >= 0) close(fds[i]);
            close(client);
            break;
        }

        if (nfd < 2 || fds[0] < 0 || fds[1] < 0) {
            rep.status = 12;
            send(client, &rep, sizeof(rep), MSG_NOSIGNAL);
            for (unsigned i = 0; i < nfd; i++) if (fds[i] >= 0) close(fds[i]);
            close(client);
            continue;
        }

        size_t pkt_bytes = 0;
        void *mapping = MAP_FAILED;
        uint8_t *pkt = load_packet(fds[0], ws->camera, &pkt_bytes, &mapping);
        if (!pkt) {
            rep.status = 100;
            send(client, &rep, sizeof(rep), MSG_NOSIGNAL);
            for (unsigned i = 0; i < nfd; i++) if (fds[i] >= 0) close(fds[i]);
            close(client);
            continue;
        }

        struct run_job_args rarg = {
            .sequence = job.base.sequence,
            .flags = job.base.flags,
            .isp_q8 = job.base.isp_q8,
            .sensor_temp = job.base.sensor_temp,
            .origin_us = job.base.origin_us,
            .work_dir = job.base.work_dir,
            .packet = pkt,
            .packet_bytes = pkt_bytes,
            .direct_raw = mapping!=MAP_FAILED,
            .output_fd = fds[1],
            .lsc_fd = ((job.base.flags & ARC_WFLAG_HAS_LSC) && nfd >= 3) ? fds[2] : -1,
            .win_iso_value = job.win_iso_value,
            .exif_flash_mode = job.exif_flash_mode,
            .exif_exposure_bias = job.exif_exposure_bias,
            .flash_power = job.flash_power,
            .orient_flip = job.orient_flip,
            .orient_mirror = job.orient_mirror,
            .win_flags = job.win_flags,
            .face = {job3.face[0], job3.face[1], job3.face[2], job3.face[3]},
        };
        worker_run_job(ws, &rarg, &rep);
        if (mapping!=MAP_FAILED) munmap(mapping,pkt_bytes);
        else if (pkt!=reserve_packet) free(pkt);

        send(client, &rep, sizeof(rep), MSG_NOSIGNAL);
        for (unsigned i = 0; i < nfd; i++) if (fds[i] >= 0) close(fds[i]);
        close(client);

        /* Recycle cleanly if VmRSS exceeds the 384 MiB guard ceiling. */
        if (rep.rss_kb > ARC_WORKER_MAX_RSS_KB) {
            WLOG("RE16_ARC_WORKER_RECYCLE camera=%u reason=rss rss_kb=%u limit_kb=%u jobs=%u",
                 ws->camera, rep.rss_kb, (unsigned)ARC_WORKER_MAX_RSS_KB, ws->jobs_done);
            break;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 8)
        return 64;
    setvbuf(stdout, NULL, _IONBF, 0);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_stop_signal);
    signal(SIGINT, on_stop_signal);

    /* N5b #8: Do not cap RLIMIT_AS to 512 MiB; Adreno EGL/shader-compiler VA
     * mappings plus 40 MB RAW16 and 30 MB NV12 can exceed 512 MiB virtual address
     * space even when physical RSS is well under 384 MiB. Physical memory is
     * enforced via post-job VmRSS recycling (ARC_WORKER_MAX_RSS_KB = 384 MiB)
     * and the daemon's fail-closed MemAvailable floor (350 MiB). */

    const char *icaros_path = argv[1];
    const char *crt_path = argv[2];
    const char *dcc_path = argv[3];
    const char *nvm_path = argv[4];
    const char *factory_path = argv[5];

    shot_time = getenv("W12_shottime")!=NULL;
    pbo_flush = getenv("W12_arcpbo")!=NULL;
    raw_fd = getenv("W12_rawfd")!=NULL;
    program_cache = getenv("W12_arccache")!=NULL;
    worker_feedopt = getenv("TALKMAN_ARC_FEEDOPT") != NULL;
    worker_warm = getenv("TALKMAN_ARC_PREWARM") != NULL;
    if (!strcmp(argv[6], "--batch")) {
        if (argc < 9)
            return 64;
        const char *outdir = argv[7];
        struct worker_state ws;
        int rc = worker_init(&ws, icaros_path, crt_path, dcc_path, nvm_path, factory_path, 0);
        if (rc)
            return rc;

        worker_prewarm(&ws);
        if (g_stop_requested) {
            worker_shutdown(&ws);
            return private_live_bytes > 4096 ? 99 : 0;
        }
        uint32_t flags = ARC_WFLAG_KEEP_META | ARC_WFLAG_ARCDIAG;
        if (getenv("TALKMAN_ARC_WIN_3A")) flags |= ARC_WFLAG_WIN_3A;
        if (getenv("TALKMAN_ARC_INPUTS")) flags |= ARC_WFLAG_ARC_INPUTS;
        const int batch_win1to1 = getenv("TALKMAN_ARC_WIN1TO1") != NULL;
        if (batch_win1to1) flags |= ARC_WFLAG_WIN1TO1 | ARC_WFLAG_WIN_3A | ARC_WFLAG_ARC_INPUTS;
        uint32_t isp_q8 = 256;
        const char *isp_env = getenv("TALKMAN_ISP_DG_Q8");
        if (isp_env) {
            unsigned v = (unsigned)atoi(isp_env);
            if (v >= 256 && v <= 65535) isp_q8 = v;
        }
        int lsc_fd = -1;
        const char *lsc_env = getenv("TALKMAN_ARC_LSC_FD");
        if (lsc_env && *lsc_env) {
            lsc_fd = atoi(lsc_env);
            if (lsc_fd >= 0) flags |= ARC_WFLAG_HAS_LSC;
        }
        float batch_face[4] = {0};
        if (talkman_arc_face_parse(getenv(TALKMAN_ARC_FACE_ENV), batch_face))
            flags |= ARC_WFLAG_FACE_ROI;

        for (int i = 8; i < argc; i++) {
            size_t pbytes = 0;
            uint8_t *pkt = read_whole_path(argv[i], &pbytes);
            if (!pkt) {
                worker_shutdown(&ws);
                return 100;
            }
            char jdir[160];
            snprintf(jdir, sizeof(jdir), "%s/job%d", outdir, i - 7);
            mkdir(jdir, 0750);
            uint32_t batch_iso = 0;
            uint8_t batch_wflags = 0;
            if (batch_win1to1 && pbytes >= 56) {
                const uint32_t *bh = (const uint32_t *)pkt;
                unsigned bcam = (bh[2] == 5344u) ? 0u : 1u;
                batch_iso = talkman_arc_win_iso_value(bcam, bh[12], bh[13], isp_q8);
                batch_wflags = ARC_WINFLAG_FLASH | ARC_WINFLAG_ORIENT;
            }
            struct run_job_args rarg = {
                .sequence = (uint32_t)(i - 7),
                .flags = flags,
                .isp_q8 = isp_q8,
                .sensor_temp = 20,
                .origin_us = worker_tick_us(),
                .work_dir = jdir,
                .packet = pkt,
                .packet_bytes = pbytes,
                .direct_raw = raw_fd,
                .output_fd = -1,
                .lsc_fd = lsc_fd,
                .win_iso_value = batch_iso,
                .exif_flash_mode = 0,
                .exif_exposure_bias = 0.0f,
                .flash_power = 0,
                .orient_flip = 0,
                .orient_mirror = 0,
                .win_flags = batch_wflags,
                .face = {batch_face[0], batch_face[1], batch_face[2], batch_face[3]},
            };
            struct arc_worker_reply rep;
            rc = worker_run_job(&ws, &rarg, &rep);
            free(pkt);
            printf("BATCH_JOB index=%u status=%u size=%ux%u bytes=%u compiles=%u links=%u "
                   "setup_us=%llu feed_us=%llu reserve_us=%llu output_us=%llu total_us=%llu "
                   "live_bytes=%u rss_kb=%u\n",
                   rep.job_index, rep.status, rep.width, rep.height, rep.output_bytes,
                   rep.compiles, rep.links,
                   (unsigned long long)rep.setup_us, (unsigned long long)rep.feed_us,
                   (unsigned long long)rep.reserve_us, (unsigned long long)rep.output_us,
                   (unsigned long long)rep.total_us, rep.live_bytes, rep.rss_kb);
            if (rc) {
                worker_shutdown(&ws);
                return rc;
            }
        }
        worker_shutdown(&ws);
        if (private_live_bytes > 4096)
            return 99;
        printf("PERSISTENT_WORKER_BATCH_DONE jobs=%d live_bytes_at_exit=%u\n",
               argc - 8, (unsigned)private_live_bytes);
        return 0;
    }

    int listen_fd = -1, ready_fd = -1;
    uint32_t camera = 0;
    for (int i = 6; i < argc; i++) {
        if (!strcmp(argv[i], "--listen-fd") && i + 1 < argc)
            listen_fd = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ready-fd") && i + 1 < argc)
            ready_fd = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--camera") && i + 1 < argc)
            camera = (uint32_t)atoi(argv[++i]);
    }
    if (listen_fd < 0 || camera > 1)
        return 64;

    struct worker_state ws;
    int rc = worker_init(&ws, icaros_path, crt_path, dcc_path, nvm_path, factory_path, camera);
    if (rc) {
        if (ready_fd >= 0) {
            uint8_t fail = (uint8_t)rc;
            ssize_t ignored = write(ready_fd, &fail, 1);
            (void)ignored;
            close(ready_fd);
        }
        return rc;
    }

    if (ready_fd >= 0) {
        uint8_t ok = 'R';
        ssize_t ignored = write(ready_fd, &ok, 1);
        (void)ignored;
        close(ready_fd);
    }

    reserve_job(camera);
    run_daemon_loop(&ws, listen_fd);
    release_job();
    worker_shutdown(&ws);
    close(listen_fd);
    return 0;
}
