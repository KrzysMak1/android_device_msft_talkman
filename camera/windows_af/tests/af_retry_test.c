/* Host test compiling the REAL af_live_bridge.c and af_worker_io.h against a
 * fake worker over a real AF_UNIX SOCK_SEQPACKET socket. Only Android platform
 * calls (properties, logcat, dlfcn, SO_PEERCRED UID mapping, monotonic clock
 * offset, and optional send/recv fault injection) are stubbed. */
#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <android/log.h>
#include <sys/system_properties.h>

#include "../af_protocol.h"
#include "../af_rgb_protocol.h"
#include "../af_worker_io.h"

#if UINTPTR_MAX > UINT32_MAX
/* Host-only platform ABI for the unused Clark divert (native host V4L2
 * has 64-bit timevals). Link non-PIE for the donor's 32-bit pointers. */
#include <linux/videodev2.h>
#define v4l2_buffer clark_test_buffer
struct __attribute__((packed)) clark_test_buffer {
 uint32_t index,type,bytesused,flags,unused[7],sequence,memory;
 union {struct v4l2_plane *planes;} m;
 uint32_t length,reserved;
};
#endif

/* --- Platform stubs (properties, logging, clock offset, dlfcn, socket hooks) --- */

struct prop_entry {
 char key[128];
 char val[PROP_VALUE_MAX];
};
static struct prop_entry g_props[32];
static unsigned g_prop_count;
static pthread_mutex_t g_prop_lock = PTHREAD_MUTEX_INITIALIZER;

static void test_prop_clear(void)
{
 pthread_mutex_lock(&g_prop_lock);
 g_prop_count = 0;
 memset(g_props, 0, sizeof(g_props));
 pthread_mutex_unlock(&g_prop_lock);
}

static void test_prop_set(const char *k, const char *v)
{
 pthread_mutex_lock(&g_prop_lock);
 for(unsigned i = 0; i < g_prop_count; ++i){
  if(!strcmp(g_props[i].key, k)){
   snprintf(g_props[i].val, sizeof(g_props[i].val), "%s", v ? v : "");
   pthread_mutex_unlock(&g_prop_lock);
   return;
  }
 }
 assert(g_prop_count < 32);
 snprintf(g_props[g_prop_count].key, sizeof(g_props[g_prop_count].key), "%s", k);
 snprintf(g_props[g_prop_count].val, sizeof(g_props[g_prop_count].val), "%s", v ? v : "");
 ++g_prop_count;
 pthread_mutex_unlock(&g_prop_lock);
}

int __system_property_get(const char *name, char *value)
{
 pthread_mutex_lock(&g_prop_lock);
 for(unsigned i = 0; i < g_prop_count; ++i){
  if(!strcmp(g_props[i].key, name)){
   snprintf(value, PROP_VALUE_MAX, "%s", g_props[i].val);
   int len = (int)strlen(value);
   pthread_mutex_unlock(&g_prop_lock);
   return len;
  }
 }
 value[0] = '\0';
 pthread_mutex_unlock(&g_prop_lock);
 return 0;
}

static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned g_log_rejects, g_log_restarts, g_log_restart_failed, g_log_trigger_failed, g_log_restores;
static unsigned g_log_io_eintr;

static void test_log_reset(void)
{
 pthread_mutex_lock(&g_log_lock);
 g_log_rejects = g_log_restarts = g_log_restart_failed = g_log_trigger_failed = g_log_restores = g_log_io_eintr = 0;
 pthread_mutex_unlock(&g_log_lock);
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
 (void)prio;
 (void)tag;
 char buf[512];
 va_list ap;
 va_start(ap, fmt);
 int n = vsnprintf(buf, sizeof(buf), fmt, ap);
 va_end(ap);
 if(getenv("VERBOSE"))fprintf(stderr, "[LOG] %s\n", buf);
 pthread_mutex_lock(&g_log_lock);
 if(strstr(buf, "RE16_AF_REJECT"))++g_log_rejects;
 if(strstr(buf, "RE16_AF_RESTART "))++g_log_restarts;
 if(strstr(buf, "RE16_AF_RESTART_FAILED"))++g_log_restart_failed;
 if(strstr(buf, "RE16_AF_TRIGGER_FAILED"))++g_log_trigger_failed;
 if(strstr(buf, "RESTORE_NATIVE"))++g_log_restores;
 if(strstr(buf, "RE16_AF_IO ") && (strstr(buf, "txEINTR=1") || strstr(buf, "rxEINTR=1") || strstr(buf, "txEINTR=2") || strstr(buf, "rxEINTR=2")))++g_log_io_eintr;
 pthread_mutex_unlock(&g_log_lock);
 return n;
}

/* Virtual clock offset so deadline tests do not sleep for seconds. */
static uint64_t g_clock_offset_us;

static int test_clock_gettime(clockid_t clk, struct timespec *ts)
{
 int rc = clock_gettime(clk, ts);
 if(rc == 0 && clk == CLOCK_MONOTONIC && g_clock_offset_us){
  uint64_t total_ns = (uint64_t)ts->tv_nsec + (g_clock_offset_us % 1000000u) * 1000u;
  ts->tv_sec += (time_t)(g_clock_offset_us / 1000000u + total_ns / 1000000000u);
  ts->tv_nsec = (long)(total_ns % 1000000000u);
 }
 return rc;
}

/* Socket hooks ONLY for the production client bridge under test. */
static int g_inject_eintr_send, g_inject_eintr_recv;
static int g_inject_enobufs_send;
static unsigned g_inject_after_cmd2_sends;
static unsigned g_cmd2_send_seen;
static int g_small_socket;
static int g_shared_worker;
static int g_record;
static unsigned g_replies[2];
static struct af_rgb_reply g_wire[2][8];

static int test_getsockopt(int fd, int level, int optname, void *optval, socklen_t *optlen)
{
 int rc = getsockopt(fd, level, optname, optval, optlen);
 if(rc == 0 && level == SOL_SOCKET && optname == SO_PEERCRED && optval && optlen && *optlen >= sizeof(struct ucred)){
  struct ucred *cred = (struct ucred *)optval;
  if(cred->uid == getuid())cred->uid = 1006u;
  if(g_small_socket){
   int bytes = 4096;
   assert(!setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bytes, sizeof(bytes)));
  }
 }
 return rc;
}

static ssize_t test_send(int fd, const void *buf, size_t len, int flags)
{
#ifdef TALKMAN_SOCKETPAIR_HOST
 if(g_small_socket && len > 3072){errno = ENOBUFS;return -1;}
#endif
 if(len >= sizeof(struct af_request)){
  const struct af_request *q = (const struct af_request *)buf;
  if(q->command == 2){
   ++g_cmd2_send_seen;
   if(g_inject_after_cmd2_sends && g_cmd2_send_seen == g_inject_after_cmd2_sends){
    if(g_inject_enobufs_send > 0){--g_inject_enobufs_send;errno = ENOBUFS;return -1;}
    if(g_inject_eintr_send > 0){--g_inject_eintr_send;--g_cmd2_send_seen;errno = EINTR;return -1;}
   }
  }
 }
 return send(fd, buf, len, flags);
}

static ssize_t test_recv(int fd, void *buf, size_t len, int flags)
{
 if(g_inject_after_cmd2_sends && g_cmd2_send_seen == g_inject_after_cmd2_sends && g_inject_eintr_recv > 0){
  --g_inject_eintr_recv;
  errno = EINTR;
  return -1;
 }
#ifdef TALKMAN_SOCKETPAIR_HOST
 struct pollfd p={fd,POLLIN,0};
 int rc=poll(&p,1,100);
 if(rc<=0){if(!rc)errno=EAGAIN;return -1;}
#endif
 ssize_t n = recv(fd, buf, len, flags);
 if(n == (ssize_t)len && (len == sizeof(struct af_reply) || len == sizeof(struct af_rgb_reply)) && g_record){
  unsigned i = g_record - 1;
  assert(g_replies[i] < 8);
  memcpy(&g_wire[i][g_replies[i]++], buf, len);
 }
 return n;
}

/* Native q3a core stubs for dlopen/dlsym/dladdr/callbacks. */
static unsigned g_focus_completions;
static int g_focus_last_status;
static unsigned g_focus_focused_count, g_focus_failed_count, g_focus_scanning_count;
static uint32_t g_lens_moves[64];
static unsigned g_lens_move_count;
static int g_fail_next_move_ack;

static void stub_pack(void *obj, void *out)
{
 memcpy(out, (uint8_t *)obj + 0x4cb0, 0xc90);
}

static void stub_focus_status(void *obj, int status, int force)
{
 (void)obj;
 (void)force;
 g_focus_last_status = status;
 if(status == 1){++g_focus_completions;++g_focus_focused_count;}
 else if(status == 2){++g_focus_completions;++g_focus_failed_count;}
 else if(status == 3){++g_focus_scanning_count;}
}

static int stub_move_cb(void *output, int32_t port)
{
 (void)port;
 if(g_fail_next_move_ack){
  g_fail_next_move_ack = 0;
  return 0;
 }
 const uint8_t *raw = (const uint8_t *)output;
 struct talkman_native_af_move mv;
 memcpy(&mv, raw + 0x3c, sizeof(mv));
 assert(mv.move == 1 && mv.use_dac == 1 && mv.intervals == 1);
 assert(g_lens_move_count < 64);
 g_lens_moves[g_lens_move_count++] = mv.position[0];
 return 1;
}

static int g_dummy_q3a_handle;
static int g_dummy_actuator_marker;

static void *test_dlopen(const char *path, int flags)
{
 (void)flags;
 if(path && !strcmp(path, "libmmcamera2_q3a_core.so"))return &g_dummy_q3a_handle;
 return NULL;
}

static void *test_dlsym(void *handle, const char *sym)
{
 if(handle == &g_dummy_q3a_handle){
  if(!strcmp(sym, "af_util_pack_output"))return (void *)stub_pack;
  if(!strcmp(sym, "af_util_update_focus_status"))return (void *)stub_focus_status;
 }
 return NULL;
}

static int test_dlclose(void *handle)
{
 (void)handle;
 return 0;
}

static int test_dladdr(const void *addr, Dl_info *info)
{
 memset(info, 0, sizeof(*info));
 if(addr == (const void *)&g_dummy_actuator_marker){
  info->dli_fname = "/vendor/lib/libactuator_talkman_bu24210_test.so";
  return 1;
 }
 return 0;
}

static char g_socket_path[96];

/* Redirect ONLY the platform hooks for the real af_live_bridge.c included below. */
#define AF_SOCKET g_socket_path
#define clock_gettime test_clock_gettime
#undef getsockopt
#define getsockopt test_getsockopt
#undef send
#define send test_send
#define recv test_recv
#define dlopen test_dlopen
#define dlsym test_dlsym
#define dlclose test_dlclose
#define dladdr test_dladdr

#include "../af_live_bridge.c"

#undef AF_SOCKET
#undef clock_gettime
#undef getsockopt
#ifdef TALKMAN_SOCKETPAIR_HOST
#define getsockopt host_getsockopt
#endif
#undef send
#ifdef TALKMAN_SOCKETPAIR_HOST
#define send host_send
#endif
#undef recv
#undef dlopen
#undef dlsym
#undef dlclose
#undef dladdr

int talkman_aec_timing_v1(unsigned profile, uint64_t start, uint64_t now, unsigned lines,
                          struct talkman_aec_timing *out)
{
 (void)profile; (void)start; (void)now; (void)lines; (void)out;
 return -1;
}

/* --- Fake worker over a REAL AF_UNIX SOCK_SEQPACKET socket using REAL af_worker_io.h --- */

enum worker_fault {
 FAULT_NONE = 0,
 FAULT_CLOSE_AFTER_N,
 FAULT_SHORT_REPLY,
 FAULT_DELAYED_REPLY,
 FAULT_TWO_FAILURES,
 FAULT_FAIL_ON_RESTART_BEGIN,
 FAULT_ALGO_REJECT_INPUT,
 FAULT_WORKER_STATUS_ERR,
 FAULT_CLOSE_AFTER_FOCUS,
};

struct fake_worker {
 int server_fd;
 int stop_pipe[2];
 pthread_t thread;
 pthread_mutex_t lock;
 enum worker_fault fault;
 unsigned fault_after_frames;
 unsigned delay_ms;
 unsigned connections;
 unsigned resets;
 unsigned cmd2_total;
 unsigned last_conn_cmd2;
 uint32_t last_begin_flags;
 float last_begin_roi[4];
 uint32_t first_begin_flags;
 float first_begin_roi[4];
 uint32_t last_begin_mode;
 int allow_replace;
};

static const uint32_t k_target_dacs[4] = {800u, 900u, 1000u, 1050u};

static void worker_build_reply(struct af_rgb_reply *r, const struct af_request *q,
                               unsigned step, int is_rgb, uint32_t rgb_identity)
{
 memset(r, 0, sizeof(*r));
 r->base.magic = TALKMAN_AF_MAGIC;
 r->base.sequence = q->sequence;
 r->base.frame = q->frame;
 r->base.status = 0;
 r->base.input_accepted = 1;
 r->base.window[0] = 0.5f;
 r->base.window[1] = 0.5f;
 r->base.window[2] = 0.55f;
 r->base.window[3] = 0.55f;
 r->base.h = 14;
 r->base.v = 14;
 if(step == 0){
  /* BEGIN (command == 1): search starts, initial move to k_target_dacs[0]. */
  r->base.original_result[0] = 1u; /* searching */
  r->base.original_result[1] = 2u; /* move */
  r->base.original_result[2] = k_target_dacs[0];
  r->base.original_result[3] = 0u; /* 0 ms settle for fast host test */
 }else if(step < 4){
  r->base.original_result[0] = 1u; /* searching */
  r->base.original_result[1] = 2u; /* move */
  r->base.original_result[2] = k_target_dacs[step];
  r->base.original_result[3] = 0u;
 }else{
  r->base.original_result[0] = 4u; /* focused */
  r->base.original_result[1] = 0u; /* no move */
  r->base.original_result[2] = 0xffffffffu;
  r->base.original_result[3] = 0u;
 }
 if(is_rgb){
  r->version = TALKMAN_AF_RGB_VERSION;
  r->source_frame = q->frame;
  r->identity = rgb_identity;
  r->normalized_fnv = 0x12345678u;
  r->h = 64;
  r->v = 48;
 }
}

static void *worker_main(void *arg)
{
 struct fake_worker *w = (struct fake_worker *)arg;
 const uid_t my_uid = getuid();
 int pending_client = -1;
 struct ucred pending_peer = {0};
 struct {
  struct af_rgb_request q;
  struct af_pd_sample ext;
 } *packet = calloc(1, sizeof(*packet));
 assert(packet != NULL);

 for(;;){
  int client = -1;
  struct ucred peer = {0};
  if(pending_client >= 0){
   client = pending_client;
   peer = pending_peer;
   pending_client = -1;
  }else{
   struct pollfd fds[2] = {
    {.fd = w->server_fd, .events = POLLIN},
    {.fd = w->stop_pipe[0], .events = POLLIN},
   };
   int prc = poll(fds, 2, -1);
   if(prc < 0){
    if(errno == EINTR)continue;
    break;
   }
   if(fds[1].revents & POLLIN)break;
   if(!(fds[0].revents & POLLIN))continue;
   client = accept4(w->server_fd, NULL, NULL, SOCK_CLOEXEC);
   if(client < 0){
    if(errno == EINTR)continue;
    break;
   }
   socklen_t len = sizeof(peer);
   if(getsockopt(client, SOL_SOCKET, SO_PEERCRED, &peer, &len) || (peer.uid != 0 && peer.uid != my_uid)){
    close(client);
    continue;
   }
  }
  (void)peer;
  pthread_mutex_lock(&w->lock);
  const unsigned conn_id = ++w->connections;
  const int allow_replace = w->allow_replace;
  pthread_mutex_unlock(&w->lock);
  if(allow_replace)af_worker_set_send_timeout(client, 100u);

  unsigned conn_cmd2 = 0;
  struct talkman_shm channel = {0};
  int engine_started = 0;
  for(;;){
   if(allow_replace){
    int next_fd = -1;
    struct ucred next_peer = {0};
    int wait_err = 0;
    /* Wait on stop_pipe too? Only when testing replacement; client close or new connect wakes af_worker_wait_client immediately. */
    int wrc = af_worker_wait_client(w->server_fd, client, my_uid, 1, &next_fd, &next_peer, &wait_err);
    if(wrc == AF_WORKER_WAIT_CONTINUE)continue;
    if(wrc == AF_WORKER_WAIT_REPLACED){
     pending_client = next_fd;
     pending_peer = next_peer;
     break;
    }
    if(wrc == AF_WORKER_WAIT_ERROR)break;
   }
   ssize_t n = g_shared_worker ? talkman_shm_receive(&channel, client, packet, sizeof(*packet))
                               : recv(client, packet, sizeof(*packet), MSG_TRUNC);
   if(getenv("VERBOSE"))fprintf(stderr, "worker rx=%zd errno=%d shared=%d slot=%p\n", n, errno, g_shared_worker, (void *)channel.slot);
   if(n == TALKMAN_SHM_READY)continue;
   if(n < 0 && errno == EINTR)continue;
   if(n <= 0)break;
   size_t bytes = (size_t)n;
   int is_rgb = (bytes == sizeof(packet->q));
   if(!is_rgb && bytes != sizeof(packet->q.base))break;
   const struct af_request *q = &packet->q.base;
   if(channel.slot)assert(talkman_shm_match(&channel, q->sequence));

   pthread_mutex_lock(&w->lock);
   const enum worker_fault fault = w->fault;
   const unsigned fault_n = w->fault_after_frames;
   const unsigned delay_ms = w->delay_ms;
   if(q->command == 1){
    ++w->resets;
    w->last_begin_flags = q->flags;
    w->last_begin_mode = q->mode;
    memcpy(w->last_begin_roi, q->roi, sizeof(q->roi));
    if(w->resets == 1){
     w->first_begin_flags = q->flags;
     memcpy(w->first_begin_roi, q->roi, sizeof(q->roi));
    }
    conn_cmd2 = 0;
    engine_started = 1;
   }else if(q->command == 2){
    assert(engine_started == 1); /* fresh connection MUST reset via command==1 first */
    ++w->cmd2_total;
    ++conn_cmd2;
    w->last_conn_cmd2 = conn_cmd2;
   }
   pthread_mutex_unlock(&w->lock);

   if(q->command == 1 && fault == FAULT_FAIL_ON_RESTART_BEGIN && conn_id == 2){
    /* Fail immediately during the restarted trigger's BEGIN. */
    break;
   }

   if(q->command == 2){
    if(fault == FAULT_CLOSE_AFTER_N && conn_id == 1 && conn_cmd2 == fault_n){
     break; /* close without replying -> immediate EOF / -3 */
    }
    if(fault == FAULT_TWO_FAILURES && (conn_id == 1 || conn_id == 2) && conn_cmd2 == fault_n){
     break;
    }
    if(fault == FAULT_FAIL_ON_RESTART_BEGIN && conn_id == 1 && conn_cmd2 == fault_n){
     break;
    }
    if(fault == FAULT_SHORT_REPLY && conn_id == 1 && conn_cmd2 == fault_n){
     char short_buf[40] = {0};
     (void)send(client, short_buf, sizeof(short_buf), MSG_NOSIGNAL);
     break;
    }
    if(fault == FAULT_DELAYED_REPLY && conn_id == 1 && conn_cmd2 == fault_n){
     usleep(delay_ms * 1000u);
     if(channel.slot)assert(talkman_shm_match(&channel, q->sequence));
    }
   }

   struct af_rgb_reply reply;
   worker_build_reply(&reply, q, q->command == 1 ? 0u : conn_cmd2, is_rgb,
                      is_rgb ? packet->q.rgb.identity : 0u);
   if(q->command == 2 && fault == FAULT_ALGO_REJECT_INPUT && conn_id == 1 && conn_cmd2 == fault_n){
    reply.base.input_accepted = 0;
   }
   if(q->command == 2 && fault == FAULT_WORKER_STATUS_ERR && conn_id == 1 && conn_cmd2 == fault_n){
    reply.base.status = 5u;
   }

   size_t reply_bytes = is_rgb ? sizeof(reply) : sizeof(reply.base);
   int send_err = 0;
   ssize_t sent = af_worker_send_reply(client, &reply, reply_bytes, allow_replace, &send_err);
   if(sent != (ssize_t)reply_bytes)break;
   if(fault == FAULT_CLOSE_AFTER_FOCUS && conn_id == 1 && reply.base.original_result[0] == 4u)break;
  }
  talkman_shm_close(&channel);
  close(client);
 }
 if(pending_client >= 0)close(pending_client);
 free(packet);
 return NULL;
}

static void worker_start(struct fake_worker *w, enum worker_fault fault,
                         unsigned fault_n, unsigned delay_ms, int allow_replace)
{
 memset(w, 0, sizeof(*w));
 pthread_mutex_init(&w->lock, NULL);
 w->fault = fault;
 w->fault_after_frames = fault_n;
 w->delay_ms = delay_ms;
 w->allow_replace = allow_replace;
 assert(pipe(w->stop_pipe) == 0);
 w->server_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
 assert(w->server_fd >= 0);
 struct sockaddr_un addr = {.sun_family = AF_UNIX};
 snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", g_socket_path);
 unlink(addr.sun_path);
 assert(bind(w->server_fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
 assert(listen(w->server_fd, 4) == 0);
 assert(pthread_create(&w->thread, NULL, worker_main, w) == 0);
}

static void worker_stop(struct fake_worker *w)
{
 char b = 1;
 ssize_t wr = write(w->stop_pipe[1], &b, 1);
 (void)wr;
 pthread_join(w->thread, NULL);
#ifdef TALKMAN_SOCKETPAIR_HOST
 close(listener_write);
#endif
 close(w->server_fd);
 close(w->stop_pipe[0]);
 close(w->stop_pipe[1]);
 unlink(g_socket_path);
 pthread_mutex_destroy(&w->lock);
}

/* --- Harness helpers driving REAL talkman_af_set / talkman_af_process_live / talkman_af_destroy --- */

struct fake_camera {
 uint8_t obj[0x9000];
 uint8_t out[0xc90];
 uint8_t stats[64];
 struct talkman_bf_frame bf;
 uint32_t frame;
};

static int dummy_orig_set(void *p, void *o, void *obj)
{
 (void)p; (void)o; (void)obj;
 return 1;
}

static void dummy_orig_process(void *s, void *o, void *obj)
{
 (void)s; (void)o; (void)obj;
}

static void dummy_orig_destroy(void *obj)
{
 (void)obj;
}

static void reset_test_globals(int afretry, int afresume)
{
 test_prop_clear();
 test_prop_set("persist.camera.talkman.windowsaf", "1");
 test_prop_set("persist.camera.talkman.windowscaf", "1");
 if(afretry)test_prop_set("persist.camera.talkman.afretry", "1");
 if(afresume)test_prop_set("persist.vendor.camera.talkman.re16.afresume", "1");
 test_log_reset();
 g_clock_offset_us = 0;
 g_inject_eintr_send = 0;
 g_inject_eintr_recv = 0;
 g_inject_enobufs_send = 0;
 g_inject_after_cmd2_sends = 0;
 g_cmd2_send_seen = 0;
 g_focus_completions = 0;
 g_focus_last_status = 0;
 g_focus_focused_count = 0;
 g_focus_failed_count = 0;
 g_focus_scanning_count = 0;
 g_lens_move_count = 0;
 memset(g_lens_moves, 0, sizeof(g_lens_moves));
 g_fail_next_move_ack = 0;
}

static void camera_init(struct fake_camera *c, uint32_t af_mode, int with_touch_roi)
{
 memset(c, 0, sizeof(*c));
 c->frame = 100u;
 /* Rear 4992x3744 readout, mode AUTO=2 or CAF=3, initial lens index 500, move callback & dummy port. */
 put32(c->obj, 0x3b64, 4992u);
 put32(c->obj, 0x3b60, 3744u);
 put32(c->obj, 0x3d5c, af_mode);
 put32(c->obj, 0x10d4, 500u);
 put32(c->obj, 0x5968, 0x1234u); /* non-zero opaque port id */
 put32(c->obj, 0x596c, (uint32_t)(uintptr_t)stub_move_cb);
 put32(c->obj, 0x8794, 0u);
 put32(c->obj, 0x5984, c->frame);
 /* Donor initial BF config in 0x3c18 (distinct magic so we can verify backup preservation). */
 put32(c->obj, 0x3c18, 77u);
 put32(c->obj, 0x3c18 + 8, 0xdeadbeefu);

 /* type=2: attach rear BU24210 actuator so s->owned becomes 1. */
 uint32_t p2[8] = {2u, 0, 0, 0, (uint32_t)(uintptr_t)&g_dummy_actuator_marker, 0, 0, 0};
 talkman_af_set(p2, c->out, c->obj, dummy_orig_set);

 /* type=21: full 4992x3744 viewport. */
 uint32_t p21[12] = {21u, 0, 0u, 0u, 4992u, 3744u, 0u, 0u, 0u, 0u, 4992u, 3744u};
 talkman_af_set(p21, c->out, c->obj, dummy_orig_set);

 /* type=22: preview runmode=1. */
 uint32_t p22[4] = {22u, 0, 1u, 0};
 talkman_af_set(p22, c->out, c->obj, dummy_orig_set);

 if(with_touch_roi){
  /* type=13: single touch ROI at (1200, 900, 400, 400); struct af_region is uint16_t[4]. */
  uint32_t p13[12] = {13u, 0, 0u, 2u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u};
  struct af_region roi = {1200u, 900u, 400u, 400u};
  memcpy((uint8_t *)p13 + 24, &roi, sizeof(roi));
  talkman_af_set(p13, c->out, c->obj, dummy_orig_set);
 }
}

static void camera_trigger_tap(struct fake_camera *c)
{
 uint32_t p6[4] = {6u, 0, 0, 0};
 put32(c->obj, 0x5984, c->frame);
 int rc = talkman_af_set(p6, c->out, c->obj, dummy_orig_set);
 struct af_live *s = find(c->obj, 0);
 assert(rc == 1 && s && s->phase == 1);
}

static void camera_lock_caf(struct fake_camera *c)
{
 uint32_t p15[4] = {15u, 0, 1u, 0};
 put32(c->obj, 0x5984, c->frame);
 talkman_af_set(p15, c->out, c->obj, dummy_orig_set);
}

static void camera_step_frame(struct fake_camera *c, int with_rgb)
{
 ++c->frame;
 put32(c->obj, 0x5984, c->frame);
 struct af_live *s = find(c->obj, 0);
 assert(s != NULL);

 /* Echo the currently active requested BF config from s->object + 0x3c18. */
 memset(&c->bf, 0, sizeof(c->bf));
 uint32_t gen = get32(c->obj, 0x3c18);
 uint32_t h = get32(c->obj, 0x3c18 + 0xec);
 uint32_t v = get32(c->obj, 0x3c18 + 0xf0);
 if(!h || h > 18)h = 14;
 if(!v || v > 14)v = 14;
 c->bf.config_id = gen;
 c->bf.h = h;
 c->bf.v = v;
 uint32_t count_per_plane = (s->phase == 1 && s->geometry.pixels) ? (s->geometry.pixels / 4u) : 100u;
 for(unsigned ch = 0; ch < 4; ++ch){
  for(unsigned i = 0; i < h * v; ++i){
   c->bf.count[ch][i] = count_per_plane;
   c->bf.sum[ch][i] = count_per_plane * 50u;
   c->bf.sharp[ch][i] = (uint64_t)count_per_plane * 500u;
  }
 }
 if(with_rgb){
  if(!s->rgb_wire)s->rgb_wire = calloc(1, sizeof(*s->rgb_wire));
  assert(s->rgb_wire != NULL);
  s->rgb_wire->rgb.frame = c->frame;
  s->rgb_wire->rgb.identity = 0x00010001u;
  s->rgb_wire->rgb.received_us = now_us();
  s->rgb_wire->rgb.grid.h = 64;
  s->rgb_wire->rgb.grid.v = 48;
  s->rgb_wire->rgb.grid.region_w = 16;
  s->rgb_wire->rgb.grid.region_h = 16;
  s->rgb_wire->rgb.grid.pixels = 256;
  for(unsigned ch = 0; ch < 4; ++ch)s->rgb_wire->rgb.grid.maximum[ch] = 255;
  /* Store into the measurement cache so af_measure_attach_hist finds it for CAF. */
  struct af_measure_port *m = measure_ports + (s - slots);
  pthread_mutex_lock(&measure_guard);
  m->rgb.session = 0x00010000u;
  assert(af_rgb_store(&m->rgb, 0x00010001u, c->frame, &s->rgb_wire->rgb.grid, now_us()) == 0);
  pthread_mutex_unlock(&measure_guard);
 }

 memset(c->stats, 0, sizeof(c->stats));
 put32(c->stats, 0, 4u); /* BF flag */
 put32(c->stats, 4, c->frame);
#if UINTPTR_MAX > UINT32_MAX
 static struct talkman_bf_frame bf;
 bf = c->bf;
 assert((uintptr_t)&bf <= UINT32_MAX);
 put32(c->stats, 0x14, (uint32_t)(uintptr_t)&bf);
#else
 put32(c->stats, 0x14, (uint32_t)(uintptr_t)&c->bf);
#endif
 talkman_af_process_live(c->stats, c->out, c->obj, dummy_orig_process);
}

static void camera_cleanup(struct fake_camera *c)
{
 talkman_af_destroy(c->obj, NULL, dummy_orig_destroy);
}

/* --- Individual test cases --- */

static void test_undisturbed_identical(void)
{
 uint32_t seq_off[64], seq_on[64];
 unsigned n_off = 0, n_on = 0;

 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_NONE, 0, 0, mode);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 0);
  struct af_live *s = find(c.obj, 0);
  assert(s->phase == 3);
  assert(g_focus_completions == 1);
  assert(g_focus_focused_count == 1);
  assert(g_focus_failed_count == 0);
  assert(g_log_restarts == 0);
  assert(w.connections == 1 && w.resets == 1);
  if(mode == 0){
   n_off = g_lens_move_count;
   memcpy(seq_off, g_lens_moves, n_off * sizeof(uint32_t));
  }else{
   n_on = g_lens_move_count;
   memcpy(seq_on, g_lens_moves, n_on * sizeof(uint32_t));
  }
  camera_cleanup(&c);
  worker_stop(&w);
 }

 assert(n_off == 4 && n_on == 4);
 assert(memcmp(seq_off, seq_on, n_off * sizeof(uint32_t)) == 0);
 assert(seq_off[0] == 800 && seq_off[1] == 900 && seq_off[2] == 1000 && seq_off[3] == 1050);
 printf("PASS: undisturbed tap identical with afretry=0 and afretry=1 (lens seq %u,%u,%u,%u)\n",
        seq_on[0], seq_on[1], seq_on[2], seq_on[3]);
}

static void test_worker_closes_after_n(void)
{
 /* Switch OFF: fails once, phase-2 handover emits no second completion. */
 {
  reset_test_globals(0, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, 0);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 5; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1);
  assert(g_focus_failed_count == 1);
  assert(g_focus_focused_count == 0);
  assert(g_log_trigger_failed == 1);
  assert(g_log_restarts == 0);
  assert(w.connections == 1);
  /* Verify original donor config backup was restored to 0x3c18+8. */
  assert(get32(c.obj, 0x3c18 + 8) == 0xdeadbeefu);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* Switch ON: restarts once with fresh connection/engine, same ROI, normal begin lens path, completes once. */
 {
  reset_test_globals(1, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  struct af_live *s = find(c.obj, 0);
  const uint64_t orig_search_deadline = s->search_deadline;
  for(unsigned i = 0; i < 8; ++i)camera_step_frame(&c, 0);
  assert(s->phase == 3);
  assert(s->search_deadline == orig_search_deadline); /* deadline NOT extended */
  assert(g_focus_completions == 1);
  assert(g_focus_focused_count == 1);
  assert(g_focus_failed_count == 0);
  assert(g_log_restarts == 1);
  assert(g_log_trigger_failed == 0);
  assert(w.connections == 2 && w.resets == 2);
  /* Same ROI preserved across restart. */
  assert((w.first_begin_flags & 1u) == 1u);
  assert(w.last_begin_flags == w.first_begin_flags);
  assert(memcmp(w.last_begin_roi, w.first_begin_roi, sizeof(w.first_begin_roi)) == 0);
  /* Lens moved on initial begin (800), frame 1 (900), then restarted begin (800 -> 900 -> 1000 -> 1050). */
  assert(g_lens_move_count == 6);
  assert(g_lens_moves[0] == 800 && g_lens_moves[1] == 900 &&
         g_lens_moves[2] == 800 && g_lens_moves[3] == 900 &&
         g_lens_moves[4] == 1000 && g_lens_moves[5] == 1050);
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: worker closes after N frames (off=1 failure, on=1 restart + 1 focus completion, same ROI)\n");
}

static void test_short_reply(void)
{
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_SHORT_REPLY, 2u, 0, mode);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 8; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1);
  if(mode == 0){
   assert(g_focus_failed_count == 1 && g_log_restarts == 0);
  }else{
   assert(g_focus_focused_count == 1 && g_log_restarts == 1 && w.connections == 2);
  }
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: short reply (off=1 failure, on=1 restart + 1 focus completion)\n");
}

static void test_eintr(void)
{
 /* 1x EINTR on recv: handled directly inside af_exchange_io without needing a restart (both off and on). */
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  g_inject_after_cmd2_sends = 2u;
  g_inject_eintr_recv = 1;
  struct fake_worker w;
  worker_start(&w, FAULT_NONE, 0, 0, mode);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1 && g_focus_focused_count == 1);
  assert(g_log_io_eintr == 1 && g_log_restarts == 0 && w.connections == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* 2x EINTR on send: exceeds af_exchange_io's 1 retry -> off fails once, on restarts and focuses. */
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  g_inject_after_cmd2_sends = 2u;
  g_inject_eintr_send = 2;
  struct fake_worker w;
  worker_start(&w, FAULT_NONE, 0, 0, mode);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 8; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1);
  if(mode == 0){
   assert(g_focus_failed_count == 1 && g_log_restarts == 0);
  }else{
   assert(g_focus_focused_count == 1 && g_log_restarts == 1 && w.connections == 2);
  }
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: EINTR (1x retried in-place; 2x off=1 failure, on=1 restart + 1 focus completion)\n");
}

static void test_delayed_reply(void)
{
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  if(g_shared_worker)test_prop_set("persist.camera.talkman.afshm", "1");
  struct fake_worker w;
  /* 140 ms delay exceeds the real 100 ms SO_RCVTIMEO on the AF_UNIX socket. */
  worker_start(&w, FAULT_DELAYED_REPLY, 2u, 140u, mode);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 8; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1);
  if(mode == 0){
   assert(g_focus_failed_count == 1 && g_log_restarts == 0);
  }else{
   assert(g_focus_focused_count == 1 && g_log_restarts == 1 && w.connections == 2);
  }
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: delayed reply >100 ms SO_RCVTIMEO (off=1 failure, on=1 restart + 1 focus completion)\n");
}

static void test_second_failure_and_restart_failures(void)
{
 /* Second transport failure on the restarted attempt: at most 1 restart, then exactly 1 failure callback. */
 {
  reset_test_globals(1, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_TWO_FAILURES, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 10; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1);
  assert(g_focus_failed_count == 1);
  assert(g_focus_focused_count == 0);
  assert(g_log_restarts == 1);
  assert(g_log_trigger_failed == 1);
  assert(w.connections == 2 && w.resets == 2);
  assert(get32(c.obj, 0x3c18 + 8) == 0xdeadbeefu); /* donor backup intact after restart + fail */
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* Restart fails during its own command==1 BEGIN exchange: exactly 1 failure callback. */
 {
  reset_test_globals(1, 1);
  struct fake_worker w;
  worker_start(&w, FAULT_FAIL_ON_RESTART_BEGIN, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1);
  assert(g_focus_failed_count == 1);
  assert(g_log_restart_failed == 1);
  assert(g_log_trigger_failed == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* Restart fails on initial actuator ACK (move() failure) even with afresume=1: exactly 1 failure callback. */
 {
  reset_test_globals(1, 1);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  camera_step_frame(&c, 0); /* frame 1 succeeds */
  g_fail_next_move_ack = 1; /* fail the move() inside restarted begin_session() */
  camera_step_frame(&c, 0); /* frame 2 triggers restart -> move() fails */
  camera_step_frame(&c, 0); /* phase-2 handover must stay quiet */
  assert(g_focus_completions == 1);
  assert(g_focus_failed_count == 1);
  assert(g_log_trigger_failed == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: second failure, restart-begin failure, and restart-move failure (exactly 1 failure each)\n");
}

static void test_deadline_budget_and_non_transport_rejects(void)
{
 /* < 1.5 s remaining on search_deadline: MUST NOT restart. */
 {
  reset_test_globals(1, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  camera_step_frame(&c, 0);
  g_clock_offset_us = 19000000u; /* only 1.0 s left of 20 s search_deadline */
  camera_step_frame(&c, 0);
  assert(g_focus_completions == 1 && g_focus_failed_count == 1);
  assert(g_log_restarts == 0 && w.connections == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* < 1.5 s remaining on s->deadline (even with plenty of search_deadline left): MUST NOT restart. */
 {
  reset_test_globals(1, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  camera_step_frame(&c, 0);
  g_clock_offset_us = 5000000u; /* only 1.0 s left of 6 s no-progress deadline */
  camera_step_frame(&c, 0);
  assert(g_focus_completions == 1 && g_focus_failed_count == 1);
  assert(g_log_restarts == 0 && w.connections == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* Algorithm verdict (input_accepted == 0): MUST NOT restart. */
 {
  reset_test_globals(1, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_ALGO_REJECT_INPUT, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 4; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1 && g_focus_failed_count == 1);
  assert(g_log_restarts == 0 && w.connections == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* Worker protocol status error (r.status == 5): MUST NOT restart. */
 {
  reset_test_globals(1, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_WORKER_STATUS_ERR, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 4; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1 && g_focus_failed_count == 1);
  assert(g_log_restarts == 0 && w.connections == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* Immediate ENOBUFS on send (kernel 3.10 order-5 skb alloc failure): off fails, on recovers. */
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  g_inject_after_cmd2_sends = 2u;
  g_inject_enobufs_send = 1;
  struct fake_worker w;
  worker_start(&w, FAULT_NONE, 0, 0, mode);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 8; ++i)camera_step_frame(&c, 0);
  assert(g_focus_completions == 1);
  if(mode == 0)assert(g_focus_failed_count == 1 && g_log_restarts == 0);
  else assert(g_focus_focused_count == 1 && g_log_restarts == 1 && w.connections == 2);
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: <1.5 s deadline guard, algo/status non-restart, and ENOBUFS recovery\n");
}

static void test_caf_locked_vs_unlocked(void)
{
 /* Unlocked CAF with afretry=1: keeps today's behaviour (no restart, restores native AF). */
 {
  reset_test_globals(1, 1); /* afresume=1 so unlocked restore stays quiet */
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 3u, 0); /* mode 3 = CAF */
  camera_step_frame(&c, 1); /* starts passive CAF via begin(s, out, 1) */
  for(unsigned i = 0; i < 4; ++i)camera_step_frame(&c, 1);
  struct af_live *s = find(c.obj, 0);
  assert(s->phase == 2 || s->phase == 0);
  assert(g_log_restarts == 0);
  assert(g_log_trigger_failed == 0);
  assert(w.connections == 1);
  camera_cleanup(&c);
  worker_stop(&w);
 }

 /* Locked CAF trigger: off fails once, on restarts once keeping caf_locked=1 and locks focused once. */
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, mode);
  struct fake_camera c;
  camera_init(&c, 3u, 0); /* mode 3 = CAF */
  camera_step_frame(&c, 1); /* starts CAF (begin) */
  camera_lock_caf(&c);      /* lock trigger (type=15 value=1) */
  for(unsigned i = 0; i < 8; ++i)camera_step_frame(&c, 1);
  struct af_live *s = find(c.obj, 0);
  assert(g_focus_completions == 1);
  if(mode == 0){
   assert(g_focus_failed_count == 1 && g_log_restarts == 0 && w.connections == 1);
  }else{
   assert(s->phase == 3 && s->caf_locked == 1);
   assert(g_focus_focused_count == 1 && g_log_restarts == 1 && w.connections == 2 && w.resets == 2);
   assert(w.last_begin_mode == 1u);
  }
  camera_cleanup(&c);
  worker_stop(&w);
 }
 /* Locked CAF via Camera1 autoFocus() (type=6 in mode 3): afretry=1 restarts once and locks focused. */
 {
  reset_test_globals(1, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_N, 2u, 0, 1);
  struct fake_camera c;
  camera_init(&c, 3u, 0);
  camera_step_frame(&c, 1); /* starts passive CAF */
  uint32_t p6[4] = {6u, 0, 0, 0};
  put32(c.obj, 0x5984, c.frame);
  talkman_af_set(p6, c.out, c.obj, dummy_orig_set);
  for(unsigned i = 0; i < 8; ++i)camera_step_frame(&c, 1);
  struct af_live *s = find(c.obj, 0);
  assert(s->phase == 3 && s->caf_locked == 1);
  assert(g_focus_completions == 1 && g_focus_focused_count == 1);
  assert(g_log_restarts == 1 && w.connections == 2 && w.resets == 2);
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: unlocked CAF unchanged, locked CAF (Camera2 + Camera1) restarts once and locks focused\n");
}

static void test_stale_phase3_fd_and_worker_fresh_state(void)
{
 /* Stale fd kept across completed tap (phase == 3): worker closes idle client
  * right after focus, then Tap 2 arrives. Off falls back to native AF; on
  * reconnects cleanly and focuses. */
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(mode, 0);
  struct fake_worker w;
  worker_start(&w, FAULT_CLOSE_AFTER_FOCUS, 0, 0, mode);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 0);
  struct af_live *s = find(c.obj, 0);
  assert(s->phase == 3 && s->fd >= 0 && g_focus_completions == 1);
  /* Wait briefly for worker thread to close client and return to accept loop. */
  usleep(10000u);

  /* Tap 2 arrives with lower frame number (verifies no stale frame/seq state in worker). */
  g_focus_completions = g_focus_focused_count = g_focus_failed_count = 0;
  c.frame = 10u;
  uint32_t p6[4] = {6u, 0, 0, 0};
  put32(c.obj, 0x5984, c.frame);
  int rc = talkman_af_set(p6, c.out, c.obj, dummy_orig_set);
  assert(rc == 1);
  if(mode == 0){
   /* Switch off: begin() fails on stale fd, falls back to native AF (phase stays 3). */
   assert(s->phase == 3 && s->fd == -1 && w.connections == 1 && w.resets == 1);
  }else{
   /* Switch on: begin() reconnects once and Tap 2 completes focused cleanly. */
   assert(s->phase == 1 && s->fd >= 0 && w.connections == 2 && w.resets == 2);
   for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 0);
   assert(s->phase == 3 && g_focus_completions == 1 && g_focus_focused_count == 1);
  }
  camera_cleanup(&c);
  worker_stop(&w);
 }
 printf("PASS: stale phase-3 fd reconnect and fresh worker seq/frame state\n");
}

static void test_worker_prompt_replacement_of_orphaned_client(void)
{
 /* Task 3: old client holds its fd open idle (never closes); new client connects and gets prompt reply. */
 reset_test_globals(1, 0);
 struct fake_worker w;
 worker_start(&w, FAULT_NONE, 0, 0, 1);

 int stale_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
 assert(stale_fd >= 0);
 struct sockaddr_un addr = {.sun_family = AF_UNIX};
 snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", g_socket_path);
 assert(connect(stale_fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
 /* Complete 1 begin request on stale_fd, then leave stale_fd open and idle. */
 struct af_request q = {.magic = TALKMAN_AF_MAGIC, .version = TALKMAN_AF_VERSION,
                        .command = 1, .sequence = 1, .frame = 10, .physical = 800,
                        .viewport = {0, 0, 1, 1}, .zoom = 1.0f};
 struct af_reply r = {0};
 assert(send(stale_fd, &q, sizeof(q), MSG_NOSIGNAL) == (ssize_t)sizeof(q));
 assert(recv(stale_fd, &r, sizeof(r), MSG_TRUNC) == (ssize_t)sizeof(r));
 assert(r.status == 0 && r.sequence == 1);

 /* Now run a full real tap on the bridge while stale_fd is STILL open! */
 struct fake_camera c;
 camera_init(&c, 2u, 1);
 camera_trigger_tap(&c);
 for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 0);
 struct af_live *s = find(c.obj, 0);
 assert(s->phase == 3 && g_focus_completions == 1 && g_focus_focused_count == 1);
 assert(w.connections == 2 && w.resets == 2);

 /* Verify the worker closed stale_fd promptly (recv returns 0 EOF). */
 char buf[16];
 assert(recv(stale_fd, buf, sizeof(buf), MSG_DONTWAIT) == 0);
 close(stale_fd);
 camera_cleanup(&c);
 worker_stop(&w);
 printf("PASS: worker promptly replaces idle/orphaned old client without blocking\n");
}

/* Limit SO_SNDBUF (inject ENOBUFS when sandboxed) even for BEGIN. */
static void test_small_socket(void)
{
 g_shared_worker = 1;
 for(int mode = 0; mode < 2; ++mode){
  reset_test_globals(1, 0);
  if(mode)test_prop_set("persist.camera.talkman.afshm", "1");
  g_small_socket = 1;
  struct fake_worker w;
  worker_start(&w, FAULT_NONE, 0, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  uint32_t tap[4] = {6u};
  if(mode)g_record = 2;
  talkman_af_set(tap, c.out, c.obj, dummy_orig_set);
  if(mode)for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 1);
  camera_cleanup(&c);
  worker_stop(&w);
  g_record = 0;
  assert(g_focus_focused_count == (unsigned)mode);
  g_small_socket = 0;
 }
 puts("PASS: constrained socket rejects legacy BEGIN, shared tap focuses");
 test_delayed_reply();
 for(int bridge = 0; bridge < 2; ++bridge){
  reset_test_globals(1, 0);
  g_shared_worker = !bridge;
  if(bridge)test_prop_set("persist.camera.talkman.afshm", "1");
  struct fake_worker w;
  worker_start(&w, FAULT_NONE, 0, 0, 1);
  struct fake_camera c;
  camera_init(&c, 2u, 1);
  if(bridge)g_record = 1;
  camera_trigger_tap(&c);
  for(unsigned i = 0; i < 6; ++i)camera_step_frame(&c, 1);
  camera_cleanup(&c);
  worker_stop(&w);
  g_record = 0;
  assert(w.connections == 1u + bridge && w.resets == 1 && g_focus_focused_count == 1);
 }
 g_shared_worker = 0;
 assert(g_replies[0] == 5 && g_replies[1] == 5 && !memcmp(g_wire[0], g_wire[1], sizeof(g_wire[0])));
 puts("PASS: successful simulated BEGIN and four focus replies byte-identical");
 puts("PASS: mixed peers use legacy requests with exactly one BEGIN");
}

int main(void)
{
 snprintf(g_socket_path, sizeof(g_socket_path), "/tmp/talkman-af-retry-test-%d.sock", (int)getpid());
 test_small_socket();
 test_undisturbed_identical();
 test_worker_closes_after_n();
 test_short_reply();
 test_eintr();
 test_delayed_reply();
 test_second_failure_and_restart_failures();
 test_deadline_budget_and_non_transport_rejects();
 test_caf_locked_vs_unlocked();
 test_stale_phase3_fd_and_worker_fresh_state();
 test_worker_prompt_replacement_of_orphaned_client();
 printf("ALL AF RETRY TESTS PASSED\n");
 return 0;
}
