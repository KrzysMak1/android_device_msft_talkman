/* Only the parent receives HAL maps. Connection handlers inherit a snapshot
 * at fork, after the HAL has queued the map and delivered CaptureResult. */
static struct talkman_arc_hal_lsc hal_maps[8];
static unsigned next_hal_map;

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
        for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg;
             cmsg = CMSG_NXTHDR(&msg, cmsg)) {
            if (cmsg->cmsg_level != SOL_SOCKET)
                continue;
            if (cmsg->cmsg_type == SCM_CREDENTIALS &&
                cmsg->cmsg_len == CMSG_LEN(sizeof(struct ucred))) {
                struct ucred cred;
                memcpy(&cred, CMSG_DATA(cmsg), sizeof(cred));
                uid = cred.uid;
            } else if (cmsg->cmsg_type == SCM_RIGHTS && cmsg->cmsg_len >= CMSG_LEN(0)) {
                const int *fds = (const int *)CMSG_DATA(cmsg);
                for (size_t j = 0; j < (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int); ++j)
                    close(fds[j]);
            }
        }
        if (len == (ssize_t)talkman_arc_lsc_size(sample.camera) && !(msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) &&
            (uid == 1047 || uid == 1006) && talkman_arc_lsc_valid(&sample))
            hal_maps[next_hal_map++ % (sizeof(hal_maps) / sizeof(hal_maps[0]))] = sample;
    }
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
