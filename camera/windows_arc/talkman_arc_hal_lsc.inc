/* Only the parent receives HAL maps. Connection handlers inherit a snapshot
 * at fork, after the HAL has queued the map and delivered CaptureResult. */
#include "arc_frame.h"
#include "talkman_arc_worker_protocol.h"
#include "talkman_arc_win1to1.h"
static struct arc_frame arc_frames[ARC_FRAME_SLOTS];
static unsigned next_arc_frame;
static struct arc_frame_v2 arc_frames_v2[ARC_FRAME_V2_SLOTS];
static unsigned next_arc_frame_v2;
static struct talkman_arc_hal_lsc hal_maps[8];
static unsigned char dng_rggb[8];
static unsigned next_hal_map;
static void (*hal_lifecycle_cb)(const struct arc_lifecycle_msg *, pid_t, uid_t);
static void (*hal_activity_cb)(uint32_t);

static int open_hal_lsc_socket(void)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;

    const int enable = 1;
    struct sockaddr_un address;
    const socklen_t address_size = talkman_arc_lsc_address(&address);
    if (setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &enable, sizeof(enable)) ||
        bind(fd, (struct sockaddr *)&address, address_size)) {
        close(fd);
        return -1;
    }
    return fd;
}

static void receive_hal_lsc(int fd)
{
    /* Bound work even if several HAL requests arrived before poll woke up. */
    for (unsigned i = 0; i < 32; ++i) {
        struct talkman_arc_hal_lsc sample = {0};
        struct iovec iov = { &sample, sizeof(sample) };
        union {
            struct cmsghdr alignment;
            char bytes[CMSG_SPACE(sizeof(struct ucred))];
        } control;
        struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
            .msg_control = control.bytes, .msg_controllen = sizeof(control.bytes) };
        const ssize_t len = recvmsg(fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (len < 0)
            return;
        uid_t uid = (uid_t)-1;
        pid_t pid = -1;
        for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg;
             cmsg = CMSG_NXTHDR(&msg, cmsg)) {
            if (cmsg->cmsg_level != SOL_SOCKET)
                continue;
            if (cmsg->cmsg_type == SCM_CREDENTIALS &&
                cmsg->cmsg_len == CMSG_LEN(sizeof(struct ucred))) {
                struct ucred cred;
                memcpy(&cred, CMSG_DATA(cmsg), sizeof(cred));
                uid = cred.uid;
                pid = cred.pid;
            } else if (cmsg->cmsg_type == SCM_RIGHTS && cmsg->cmsg_len >= CMSG_LEN(0)) {
                const int *fds = (const int *)CMSG_DATA(cmsg);
                for (size_t j = 0; j < (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int); ++j)
                    close(fds[j]);
            }
        }
        if ((msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || (uid != 1047 && uid != 1006))
            continue;
        if (len == (ssize_t)sizeof(struct arc_lifecycle_msg)) {
            struct arc_lifecycle_msg lmsg;
            memcpy(&lmsg, &sample, sizeof(lmsg));
            if (hal_lifecycle_cb && arc_lifecycle_valid(&lmsg))
                hal_lifecycle_cb(&lmsg, pid, uid);
        } else if (len == (ssize_t)sizeof(struct arc_frame)) {
            struct arc_frame frame;
            memcpy(&frame, &sample, sizeof frame);
            if (arc_frame_valid(&frame)) {
                arc_frames[next_arc_frame++ % ARC_FRAME_SLOTS] = frame;
                if (hal_activity_cb)
                    hal_activity_cb(frame.camera);
            }
        } else if (len == (ssize_t)sizeof(struct arc_frame_v2)) {
            struct arc_frame_v2 f2;
            memcpy(&f2, &sample, sizeof f2);
            if (arc_frame_v2_valid(&f2)) {
                arc_frame_v2_store(arc_frames_v2, ARC_FRAME_V2_SLOTS, &next_arc_frame_v2, &f2);
                if (hal_activity_cb)
                    hal_activity_cb(f2.camera);
            }
        } else if ((len == (ssize_t)talkman_arc_lsc_size(sample.camera) ||
                    len == (ssize_t)sizeof(sample)) && talkman_arc_lsc_valid(&sample)) {
            unsigned slot = next_hal_map++ % (sizeof(hal_maps) / sizeof(hal_maps[0]));
            hal_maps[slot] = sample;
            dng_rggb[slot] = !sample.camera && len == (ssize_t)sizeof(sample);
            if (hal_activity_cb)
                hal_activity_cb(sample.camera);
        }
    }
}

/* NOT 1:1 with Windows. Never use a nearest, live or ambiguous map. Keep
 * the timestamp with the mesh so the writer can repeat the match. */
static int find_dng_lsc(int packet)
{
    uint64_t ts;
    const struct talkman_arc_hal_lsc *match = NULL;
    if (pread(packet, &ts, sizeof(ts), 40) != sizeof(ts) || !ts)
        return -1;
    for (unsigned i = 0; i < sizeof(dng_rggb); ++i) {
        if (hal_maps[i].camera || hal_maps[i].raw_ns != ts) continue;
        if (match || !dng_rggb[i]) return -1;
        match = &hal_maps[i];
    }
    return match ? mfd_with("dng-lsc", match, sizeof(*match)) : -1;
}

static int find_hal_lsc_for_camera(int packet, uint64_t *raw_ns, uint32_t camera)
{
    if (pread(packet, raw_ns, sizeof(*raw_ns), 40) != sizeof(*raw_ns) || !*raw_ns)
        return -1;
    for (unsigned i = 0; i < sizeof(hal_maps) / sizeof(hal_maps[0]); ++i)
        if (camera <= 1 && hal_maps[i].camera == camera && hal_maps[i].raw_ns == *raw_ns)
            return mfd_with("arc-hal-lsc", hal_maps[i].gains, sizeof(hal_maps[i].gains));
    return -1;
}

static int find_hal_lsc(int packet, uint64_t *raw_ns)
{
    return find_hal_lsc_for_camera(packet, raw_ns, 0);
}
