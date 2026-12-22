/* Match the existing Talkman color-table format's FNV-1a file identities. */
#ifndef TALKMAN_COLOR_CALIBRATION_FILE_H
#define TALKMAN_COLOR_CALIBRATION_FILE_H

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

static int color_calibration_matches(const char *path, size_t size, uint32_t expected)
{
    struct stat status;
    uint8_t bytes[4096];
    uint32_t hash = 2166136261u;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return 0;
    int valid = !fstat(fd, &status) && S_ISREG(status.st_mode) &&
                status.st_size >= 0 && (uint64_t)status.st_size == size;
    while (valid) {
        ssize_t count = read(fd, bytes, sizeof(bytes));
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0 || (size_t)count > size) {
            valid = count == 0 && size == 0 && hash == expected;
            break;
        }
        size -= (size_t)count;
        for (ssize_t i = 0; i < count; ++i)
            hash = (hash ^ bytes[i]) * 16777619u;
    }
    return close(fd) == 0 && valid;
}

#endif
