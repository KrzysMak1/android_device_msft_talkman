#ifndef TALKMAN_NATIVE_READY_H
#define TALKMAN_NATIVE_READY_H

/* Readiness channel between the sensor library (mm-qcamera-daemon) and the
 * camera HAL (cameraserver). Both ends live in the same header so they cannot
 * drift apart.
 *
 * The daemon takes a POSIX write lock on a file for the rest of its life,
 * after the native mode tables have been installed. The HAL asks F_GETLK
 * whether a foreign write lock exists. The kernel drops the lock when the
 * daemon dies, so a stale file never reports "ready". POSIX (not flock) locks
 * are per process, so a second publish from the same process always succeeds.
 *
 * Needs no property and no new sepolicy rule: the file lives in
 * /data/vendor/camera, where the camera and hal_camera domains already have
 * create_file_perms (which includes "lock"). */
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "native_modes.h"

/* Daemon side. Returns 0 when the lock is held (idempotent), -1 otherwise. */
static inline int talkman_native_ready_publish(const char *path)
{
    static int lease = -1;
    if (lease >= 0)
        return 0;
    const int fd = open(path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0)
        return -1;
    struct flock lock;
    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    if (fcntl(fd, F_SETLK, &lock)) {
        close(fd);
        return -1;
    }
    lease = fd; /* never closed: closing would release the lock */
    return 0;
}

/* HAL side. Identify the daemon holding the write lock, if any. */
static inline pid_t talkman_native_ready_pid(const char *path)
{
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return 0;
    struct flock probe;
    memset(&probe, 0, sizeof(probe));
    probe.l_type = F_RDLCK;
    probe.l_whence = SEEK_SET;
    const int held = !fcntl(fd, F_GETLK, &probe) && probe.l_type == F_WRLCK;
    close(fd);
    return held ? probe.l_pid : 0;
}

static inline int talkman_native_ready_check(const char *path)
{
    return talkman_native_ready_pid(path) > 0;
}

#endif
