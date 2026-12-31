/* Compile the production HAL publisher and intercept only the outgoing datagram. */
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <unistd.h>
#include "../talkman_arc_hal_lsc.h"

static talkman_arc_hal_lsc sample;
static size_t bytes;
static ssize_t send_sample(int, const void *buf, size_t n, int, const sockaddr *, socklen_t)
{
    assert(n <= sizeof(sample));
    memcpy(&sample, buf, n);
    bytes = n;
    return n;
}
#define sendto send_sample
#define ALOGI(...) ((void)frame, (void)error)
#include "publish.inc"

int main()
{
    float map[TALKMAN_ARC_LSC_FLOATS];
    for (unsigned i = 0; i < TALKMAN_ARC_LSC_FLOATS; ++i) map[i] = 1 + i/1024.f;
    talkmanArcPublishLsc(0, 99, 1, map, false);
    assert(bytes == 3544);
    talkmanArcPublishLsc(0, 101, 2, map, true);
    assert(bytes == 3552 && sample.raw_ns == 101 && !sample.camera);
    assert(!memcmp(map, sample.gains, sizeof(map)));
    talkmanArcPublishLsc(1, 100, 3, map, false);
    assert(bytes == 3552 && sample.camera == 1);
    bytes = 0;
    talkmanArcPublishLsc(0, 0, 4, map, true);
    map[883] = 17;
    talkmanArcPublishLsc(0, 101, 5, map, true);
    assert(!bytes);
    puts("PASS C++ HAL legacy, full RGGB, front, timestamp and gain bounds");
}
