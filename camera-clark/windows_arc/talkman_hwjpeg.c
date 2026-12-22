/* talkman-hwjpeg (E8): encodes the NV12 render of Windows ARC with the SoC's hardware JPEG engine, through
 * the same mm_jpeg_interface / OMX.qcom.image.jpeg.encoder_pipeline path the camera HAL uses for every normal
 * photo (QCamera3PostProcessor::encodeData). One process per photo, started by talkman-icarosd for a v8
 * request (talkman_hwjpeg_protocol.h) and bounded by its timeout; a crash or hang here only makes the app keep
 * its software encoder.
 *
 *   talkman-hwjpeg <nv12_fd> <jpeg_fd> <params_fd>
 *
 * No camera, I2C or calibration access. Reads the caller's NV12 memfd, writes the JPEG into the caller's
 * output memfd. EXIF is added by the app. Exit code = HWJ_* (0 = ok). */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <linux/msm_ion.h>
#include <android/log.h>
#include "mm_jpeg_interface.h"
#include "talkman_hwjpeg_core.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "TalkmanHwJpeg", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "TalkmanHwJpeg", __VA_ARGS__)

static uint64_t now_ms(void)
{
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

/* ---- ION buffer for the engine input (same legacy ioctls as mm_jpeg_ionbuf.c) ---- */
struct ionbuf {
  int ion_fd, fd;
  struct ion_allocation_data alloc;
  struct ion_fd_data share;
  uint8_t *addr;
  size_t size;
};

#ifdef TALKMAN_HWJPEG_HOST_TEST
/* host test only (E8-hw-jpeg/tests): a memfd stands in for ION, there is no cache to maintain */
static int ion_get(struct ionbuf *b, size_t size)
{
  memset(b, 0, sizeof(*b));
  b->ion_fd = -1;
  b->size = size;
  b->alloc.len = (size + 4095u) & ~(size_t)4095u;
  b->fd = memfd_create("ion-host", MFD_CLOEXEC);
  if (b->fd < 0 || ftruncate(b->fd, (off_t)b->alloc.len)) return -1;
  b->addr = mmap(NULL, b->alloc.len, PROT_READ | PROT_WRITE, MAP_SHARED, b->fd, 0);
  if (b->addr == MAP_FAILED) { b->addr = NULL; return -4; }
  return 0;
}
static void ion_put(struct ionbuf *b)
{
  if (b->addr) munmap(b->addr, b->alloc.len);
  if (b->fd >= 0) close(b->fd);
  memset(b, 0, sizeof(*b));
  b->ion_fd = b->fd = -1;
}
static int ion_clean_inv(struct ionbuf *b) { (void)b; return 0; }
#else
static int ion_get(struct ionbuf *b, size_t size)
{
  memset(b, 0, sizeof(*b));
  b->ion_fd = b->fd = -1;
  b->size = size;
  b->ion_fd = open("/dev/ion", O_RDONLY | O_CLOEXEC);
  if (b->ion_fd < 0) return -1;
  b->alloc.len = (size + 4095u) & ~(size_t)4095u;
  b->alloc.align = 4096;
  b->alloc.flags = ION_FLAG_CACHED;
  b->alloc.heap_id_mask = 0x1u << ION_IOMMU_HEAP_ID;
  if (ioctl(b->ion_fd, ION_IOC_ALLOC, &b->alloc) < 0) return -2;
  b->share.handle = b->alloc.handle;
  if (ioctl(b->ion_fd, ION_IOC_SHARE, &b->share) < 0) return -3;
  b->fd = b->share.fd;
  b->addr = mmap(NULL, b->alloc.len, PROT_READ | PROT_WRITE, MAP_SHARED, b->fd, 0);
  if (b->addr == MAP_FAILED) { b->addr = NULL; return -4; }
  return 0;
}

static void ion_put(struct ionbuf *b)
{
  struct ion_handle_data h;
  if (b->addr) munmap(b->addr, b->alloc.len);
  if (b->fd >= 0) close(b->fd);
  if (b->ion_fd >= 0) {
    h.handle = b->alloc.handle;
    ioctl(b->ion_fd, ION_IOC_FREE, &h);
    close(b->ion_fd);
  }
  memset(b, 0, sizeof(*b));
  b->ion_fd = b->fd = -1;
}

/* The CPU wrote through a cached mapping and the engine reads with DMA: clean + invalidate first. */
static int ion_clean_inv(struct ionbuf *b)
{
  struct ion_flush_data f;
  struct ion_custom_data c;
  memset(&f, 0, sizeof(f));
  memset(&c, 0, sizeof(c));
  f.vaddr = b->addr;
  f.fd = b->fd;
  f.handle = b->share.handle;
  f.length = (unsigned int)b->size;
  c.cmd = (unsigned int)ION_IOC_CLEAN_INV_CACHES;
  c.arg = (unsigned long)&f;
  return ioctl(b->ion_fd, ION_IOC_CUSTOM, &c);
}
#endif /* TALKMAN_HWJPEG_HOST_TEST */

/* ---- job completion (callback runs on an mm_jpeg thread) ---- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv;
static int g_done, g_job_ok;
static size_t g_len;
static const uint8_t *g_out;
static volatile sig_atomic_t g_result_ready;
static volatile sig_atomic_t g_exit_code = HWJ_TIMEOUT;

static void jpeg_cb(jpeg_job_status_t status, uint32_t client, uint32_t job, mm_jpeg_output_t *out, void *user)
{
  (void)client; (void)job; (void)user;
  pthread_mutex_lock(&g_mu);
  g_job_ok = status == JPEG_JOB_STATUS_DONE && out != NULL;
  if (g_job_ok) {
    g_len = out->buf_filled_len;
    g_out = out->buf_vaddr;
  }
  g_done = 1;
  pthread_cond_signal(&g_cv);
  pthread_mutex_unlock(&g_mu);
}

/* The result is already in the output memfd when teardown starts. If the engine library hangs while closing,
 * leave with the real result instead of making the app wait for the supervisor's timeout. */
static void on_alarm(int sig)
{
  (void)sig;
  _exit(g_result_ready ? g_exit_code : HWJ_TIMEOUT);
}

static ssize_t pread_fd(void *ctx, void *buf, size_t n, uint64_t off)
{
  int fd = *(int *)ctx;
  size_t done = 0;
  while (done < n) {
    ssize_t r = pread(fd, (uint8_t *)buf + done, n - done, (off_t)(off + done));
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) return -1;
    done += (size_t)r;
  }
  return (ssize_t)done;
}

#define COPY_THREADS 3u
struct copy_job {
  const struct talkman_hwjpeg_params *p;
  const struct hwj_geometry *g;
  uint8_t *dst;
  int fd;
  unsigned part;
  int rc, started;
  pthread_t th;
};
static void *copy_main(void *arg)
{
  struct copy_job *c = arg;
  c->rc = hwj_copy_part(pread_fd, &c->fd, c->p, c->dst, c->g, c->part, COPY_THREADS);
  return NULL;
}

/* The engine library keeps /dev/jpeg0 open from create_session to destroy_session. */
static int jpeg_device_open(void)
{
#ifdef TALKMAN_HWJPEG_HOST_TEST
  {
    const char *f = getenv("HOST_JPEG_MODE_FILE");
    FILE *fp = f ? fopen(f, "r") : NULL;
    char m[32] = "";
    if (fp) { if (!fgets(m, sizeof m, fp)) m[0] = 0; fclose(fp); }
    return strncmp(m, "nohw", 4) != 0; /* host test: the engine double "lost" the device */
  }
#else
  DIR *d = opendir("/proc/self/fd");
  struct dirent *e;
  int found = 0;
  if (!d) return 1; /* cannot tell: do not block the job */
  while (!found && (e = readdir(d))) {
    char path[64], target[64];
    ssize_t n;
    snprintf(path, sizeof path, "/proc/self/fd/%s", e->d_name);
    n = readlink(path, target, sizeof target - 1);
    if (n > 0) { target[n] = 0; found = !strcmp(target, "/dev/jpeg0") || !strcmp(target, "/dev/jpeg1"); }
  }
  closedir(d);
  return found;
#endif
}

int main(int argc, char **argv)
{
  struct talkman_hwjpeg_params p;
  struct hwj_geometry g;
  struct ionbuf src;
  mm_jpeg_ops_t ops;
  mm_jpeg_encode_params_t params;
  mm_jpeg_job_t job;
  mm_dimension max_size;
  uint32_t client = 0, session = 0, job_id = 0;
  uint8_t *dst = NULL;
  size_t dst_cap = 0;
  struct stat st;
  int rc = HWJ_OK, session_ok = 0;
  const uint64_t t0 = now_ms();
  uint64_t t_ion = t0, t_copy = t0, t_open = t0, t_sess = t0, t_job = t0;
  struct copy_job cj[COPY_THREADS];
  int copy_rc = 0;
  metadata_buffer_t *meta = NULL;
  int nv12, jpg, prm;

  memset(cj, 0, sizeof(cj));
  if (argc != 4) return HWJ_ARGS;
  nv12 = atoi(argv[1]);
  jpg = atoi(argv[2]);
  prm = atoi(argv[3]);
  if (nv12 < 3 || jpg < 3 || prm < 3) return HWJ_ARGS;
  signal(SIGALRM, on_alarm);
  alarm(4); /* < the supervisor's 5 s: a hang before the result is a HWJ_TIMEOUT exit, after it a clean exit */
  {
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&g_cv, &ca);
  }

  if (pread(prm, &p, sizeof(p), 0) != (ssize_t)sizeof(p) || fstat(nv12, &st) ||
      hwj_check_params(&p, (uint64_t)st.st_size)) {
    LOGE("RE16_HWJPEG_HELPER bad parameters");
    return HWJ_PARAMS;
  }
  hwj_geometry(p.win_w, p.win_h, &g);
  memset(&src, 0, sizeof(src));
  src.ion_fd = src.fd = -1;
  memset(&ops, 0, sizeof(ops));
  const int scaled = p.dst_w != p.win_w || p.dst_h != p.win_h;

  /* 1. ION input buffer (the engine needs ION; the render sits in a memfd). The window is copied by a few
   * threads WHILE jpeg_open/create_session run: the session only registers the buffer, it does not read it. */
  if (ion_get(&src, g.frame_len)) {
    LOGE("RE16_HWJPEG_HELPER ION allocation of %u bytes failed errno=%d", g.frame_len, errno);
    ion_put(&src);
    return HWJ_ION;
  }
  t_ion = now_ms();
  for (unsigned k = 0; k < COPY_THREADS; k++) {
    cj[k].p = &p; cj[k].g = &g; cj[k].dst = src.addr; cj[k].fd = nv12; cj[k].part = k; cj[k].rc = 0;
    cj[k].started = pthread_create(&cj[k].th, NULL, copy_main, &cj[k]) == 0;
  }

  /* 2. output: the caller's memfd, mapped; the engine copies the bitstream here */
  dst_cap = (size_t)p.dst_w * p.dst_h * 3u / 2u + 65536u;
  if (ftruncate(jpg, (off_t)dst_cap)) { rc = HWJ_OUT; goto done; }
  dst = mmap(NULL, dst_cap, PROT_READ | PROT_WRITE, MAP_SHARED, jpg, 0);
  if (dst == MAP_FAILED) { dst = NULL; rc = HWJ_OUT; goto done; }
  meta = calloc(1, sizeof(*meta));
  if (!meta) { rc = HWJ_OUT; goto done; }

  /* 3. the HAL's own call sequence (QCamera3PostProcessor::encodeData) */
  max_size.w = p.win_w > p.dst_w ? p.win_w : p.dst_w;
  max_size.h = p.win_h > p.dst_h ? p.win_h : p.dst_h;
  client = jpeg_open(&ops, max_size);
  if (!client) { LOGE("RE16_HWJPEG_HELPER jpeg_open failed"); rc = HWJ_OPEN; goto done; }
  t_open = now_ms();

  memset(&params, 0, sizeof(params));
  params.num_src_bufs = 1;
  params.num_dst_bufs = 1;
  params.encode_thumbnail = 0;
  params.color_format = MM_JPEG_COLOR_FORMAT_YCBCRLP_H2V2; /* NV12 (Cb first) */
  params.thumb_color_format = MM_JPEG_COLOR_FORMAT_YCBCRLP_H2V2;
  params.quality = p.quality;
  params.jpeg_cb = jpeg_cb;
  params.userdata = NULL;
  params.rotation = 0;
  params.src_main_buf[0].index = 0;
  params.src_main_buf[0].buf_size = g.frame_len;
  params.src_main_buf[0].buf_vaddr = src.addr;
  params.src_main_buf[0].fd = src.fd;
  params.src_main_buf[0].format = MM_JPEG_FMT_YUV;
  params.src_main_buf[0].offset.num_planes = 2;
  params.src_main_buf[0].offset.mp[0].len = g.len_y;
  params.src_main_buf[0].offset.mp[0].offset = 0;
  params.src_main_buf[0].offset.mp[0].stride = (int32_t)g.stride;
  params.src_main_buf[0].offset.mp[0].scanline = (int32_t)g.scanline;
  params.src_main_buf[0].offset.mp[0].width = (int32_t)p.win_w;
  params.src_main_buf[0].offset.mp[0].height = (int32_t)p.win_h;
  params.src_main_buf[0].offset.mp[1].len = g.len_uv;
  params.src_main_buf[0].offset.mp[1].offset = 0;
  params.src_main_buf[0].offset.mp[1].stride = (int32_t)g.stride;
  params.src_main_buf[0].offset.mp[1].scanline = (int32_t)(g.scanline / 2u);
  params.src_main_buf[0].offset.mp[1].width = (int32_t)p.win_w;
  params.src_main_buf[0].offset.mp[1].height = (int32_t)(p.win_h / 2u);
  params.src_main_buf[0].offset.frame_len = g.frame_len;
  params.dest_buf[0].index = 0;
  params.dest_buf[0].buf_size = dst_cap;
  params.dest_buf[0].buf_vaddr = dst;
  params.dest_buf[0].fd = jpg;
  params.dest_buf[0].format = MM_JPEG_FMT_YUV;
  params.dest_buf[0].offset = params.src_main_buf[0].offset;
  /* the window is the input (crop done by the copy), dst_dim != src_dim makes mm_jpeg set the engine's scaler
   * (OMX input rect = window, output rect = dst; mm_jpeg_session_config_main_crop) */
  params.main_dim.src_dim.width = (int32_t)p.win_w;
  params.main_dim.src_dim.height = (int32_t)p.win_h;
  params.main_dim.dst_dim.width = (int32_t)p.dst_w;
  params.main_dim.dst_dim.height = (int32_t)p.dst_h;
  params.thumb_dim.src_dim = params.main_dim.src_dim;
  if (ops.create_session(client, &params, &session)) {
    LOGE("RE16_HWJPEG_HELPER create_session failed (device busy?)");
    rc = HWJ_SESSION;
    goto done;
  }
  session_ok = 1;
  t_sess = now_ms();
  /* If another process still had /dev/jpeg0 (EBUSY) the engine library silently falls back to its software
   * encoder (1 s instead of 60 ms, seen on the phone 17.12). That is no use here: give up, the app has its own. */
  if (!jpeg_device_open()) {
    LOGE("RE16_HWJPEG_HELPER /dev/jpeg0 not open in this process: device taken by another process");
    rc = HWJ_NOHW;
    goto done;
  }

  for (unsigned k = 0; k < COPY_THREADS; k++) {
    if (cj[k].started) { pthread_join(cj[k].th, NULL); cj[k].started = 0; }
    else cj[k].rc = hwj_copy_part(pread_fd, &nv12, &p, src.addr, &g, k, COPY_THREADS);
    if (cj[k].rc) copy_rc = cj[k].rc;
  }
  if (copy_rc) { LOGE("RE16_HWJPEG_HELPER reading the render failed errno=%d", errno); rc = HWJ_READ; goto done; }
  ion_clean_inv(&src);
  t_copy = now_ms();

  memset(&job, 0, sizeof(job));
  job.job_type = JPEG_JOB_TYPE_ENCODE;
  job.encode_job.session_id = session;
  job.encode_job.src_index = 0;
  job.encode_job.dst_index = 0;
  job.encode_job.rotation = 0;
  job.encode_job.main_dim.src_dim = params.main_dim.src_dim;
  job.encode_job.main_dim.dst_dim = params.main_dim.dst_dim;
  job.encode_job.thumb_dim.src_dim = params.main_dim.src_dim;
  job.encode_job.p_metadata = meta; /* all-invalid metadata: no EXIF/mobicat input from the HAL */
  job.encode_job.hal_version = CAM_HAL_V3;
  if (ops.start_job(&job, &job_id)) { LOGE("RE16_HWJPEG_HELPER start_job failed"); rc = HWJ_START; goto done; }

  {
    struct timespec until;
    int w = 0;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += 2;
    pthread_mutex_lock(&g_mu);
    while (!g_done && w == 0) w = pthread_cond_timedwait(&g_cv, &g_mu, &until);
    pthread_mutex_unlock(&g_mu);
    if (!g_done) { LOGE("RE16_HWJPEG_HELPER job timeout"); rc = HWJ_TIMEOUT; goto done; }
    if (!g_job_ok) { LOGE("RE16_HWJPEG_HELPER job error"); rc = HWJ_JOBERR; goto done; }
  }
  t_job = now_ms();

  {
    size_t n = 0;
    uint32_t jw = 0, jh = 0;
    /* The engine reports the bitstream through the buffer it was given (mm_jpeg_fbd: pBuffer = dst). */
    if (g_out && g_out != dst && g_len <= dst_cap) memmove(dst, g_out, g_len);
    if (g_len <= dst_cap) n = hwj_jpeg_len(dst, g_len);
    if (!n) { LOGE("RE16_HWJPEG_HELPER not a complete JPEG (len=%zu)", g_len); rc = HWJ_BADJPEG; goto done; }
    if (!hwj_jpeg_dims(dst, n, &jw, &jh) || jw != p.dst_w || jh != p.dst_h) {
      LOGE("RE16_HWJPEG_HELPER JPEG is %ux%u, wanted %ux%u", jw, jh, p.dst_w, p.dst_h);
      rc = HWJ_BADJPEG;
      goto done;
    }
    if (ftruncate(jpg, (off_t)n)) { rc = HWJ_OUT; goto done; }
    LOG("RE16_HWJPEG_HELPER ms=%u ion_ms=%u open_ms=%u session_ms=%u copy_wait_ms=%u job_ms=%u bytes=%zu win=%ux%u dst=%ux%u scaled=%d q=%u",
        (unsigned)(t_job - t0), (unsigned)(t_ion - t0), (unsigned)(t_open - t_ion), (unsigned)(t_sess - t_open),
        (unsigned)(t_copy - t_sess), (unsigned)(t_job - t_copy), n, p.win_w, p.win_h, p.dst_w, p.dst_h, scaled, p.quality);
  }

done:
  g_exit_code = rc;
  g_result_ready = 1; /* from here on SIGALRM exits with rc, whatever the teardown does */
  for (unsigned k = 0; k < COPY_THREADS; k++) /* never free the buffer under a running copy */
    if (cj[k].started) { pthread_join(cj[k].th, NULL); cj[k].started = 0; }
  if (session_ok) ops.destroy_session(session);
  if (client) ops.close(client);
  if (dst) munmap(dst, dst_cap);
  free(meta);
  ion_put(&src);
  return rc;
}
