/* Included by talkman_wineis_clark.c only (kept out of Android.mk so the existing
 * ninja graph builds it). W13b re16.diagpack: copy of every CPP frame descriptor and firmware message
 * (ASF, WNR, TNR registers per stream) that mm-qcamera-daemon submits. This
 * library is preloaded into the daemon, so its ioctl() is the one the stock
 * pproc module calls; every request is forwarded unchanged by the raw syscall
 * and only VIDIOC_MSM_CPP_CFG is read, and only while diagpack is on. */
#ifndef TALKMAN_CPP_DIAG_H
#define TALKMAN_CPP_DIAG_H
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include "../talkman_diagpack.h"

/* _IOWR('V', 192, struct msm_camera_v4l2_ioctl32_t) of the 3.10 msm8994 kernel */
#define TKD_CPP_CFG32 0xc01056c0u
#define TKD_CPP_FRAME_WORDS 22u /* up to feature_mask of msm_cpp_frame_info32_t */
#define TKD_CPP_MSG_WORDS 8192u

struct tkd_cpp_ioctl32 {
    uint32_t id, len;
    int32_t trans_code;
    uint32_t ioctl_ptr;
};

TKD_WRITER(gCppDiag, "cpp");
static struct tkd_seen gCppSeen;

static int tkd_cpp_copy(void *to, const void *from, size_t bytes)
{
    struct iovec local = {to, bytes}, remote = {(void *)from, bytes};
    return syscall(__NR_process_vm_readv, getpid(), &local, 1, &remote, 1, 0) != (long)bytes;
}

static void tkd_cpp_record(const void *argument)
{
    const int saved = errno;
    struct tkd_cpp_ioctl32 outer;
    uint32_t f[TKD_CPP_FRAME_WORDS];
    if (!tkd_cpp_copy(&outer, argument, sizeof(outer)) && outer.len >= sizeof(f) &&
        !tkd_cpp_copy(f, (const void *)(uintptr_t)outer.ioctl_ptr, sizeof(f))) {
        /* words: 0 frame_id, 3 inst_id, 4 identity, 5 client_id, 6 frame_type,
         * 7 num_strips, 9 msg_len, 10 cpp_cmd_msg, 21 feature_mask */
        struct tkd_cpp r = {(int32_t)f[0], f[4], f[3], f[5], f[6], f[7], f[21], f[9], 0, 0};
        uint32_t *msg = NULL;
        if (r.msg_len && r.msg_len <= TKD_CPP_MSG_WORDS)
            msg = (uint32_t *)malloc(r.msg_len * 4u);
        if (msg && !tkd_cpp_copy(msg, (const void *)(uintptr_t)f[10], r.msg_len * 4u)) {
            r.hash = tkd_fnv(2166136261u, msg, r.msg_len * 4u);
            r.full = (uint32_t)tkd_first_seen(&gCppSeen, &gCppDiag, r.hash);
        }
        const struct iovec v[2] = {{&r, sizeof(r)}, {msg, r.full ? r.msg_len * 4u : 0u}};
        tkd_write_v(&gCppDiag, TKD_CPP, f[0], v, 2);
        free(msg);
    }
    errno = saved;
}

__attribute__((visibility("default"))) int ioctl(int fd, int request, ...)
{
    va_list args;
    va_start(args, request);
    void *argument = va_arg(args, void *);
    va_end(args);
    if ((uint32_t)request == TKD_CPP_CFG32 && argument && tkd_enabled())
        tkd_cpp_record(argument);
    return (int)syscall(__NR_ioctl, fd, request, argument);
}
#endif
