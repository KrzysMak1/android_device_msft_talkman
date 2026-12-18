/* Included by the pinned Analyzer worker. Only the requested NV12 output
 * uses the inherited fd. Other outputs keep the harness's normal path. */
#include <errno.h>
#include <limits.h>

static int arc_write_direct(const char *descriptor, const void *pixels, size_t bytes)
{
    char *end;
    errno = 0;
    const long fd = strtol(descriptor, &end, 10);
    if (errno || end == descriptor || *end || fd < 3 || fd > INT_MAX)
        return -1;

    const unsigned char *data = pixels;
    size_t written = 0;
    while (written < bytes) {
        const ssize_t count = pwrite((int)fd, data + written, bytes - written, written);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return -1;
        written += count;
    }
    return 0;
}
