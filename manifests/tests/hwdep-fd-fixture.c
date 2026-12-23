/* Exercise only the selected C function, using a host /dev/null fd. No loads or ioctls. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef int (*acdb_get_calibration_t)(char *, int, void *);
static acdb_get_calibration_t acdb_get_calibration;
static int missing, send_result, fd, lookups, sends, closes;
static int fake_cal(char *arg, int size, void *data) {
    (void)arg; (void)size; (void)data; assert(0); return -1;
}
static int hw_util_open(int card) {
    if (card < 0) return -1;
    fd = open("/dev/null", O_RDONLY);
    assert(fd >= 0);
    return fd;
}
static void *fake_lookup(void *handle, const char *name) {
    assert(handle == NULL && !strcmp(name, "acdb_loader_get_calibration"));
    ++lookups; return missing ? NULL : (void *)fake_cal;
}
static int send_codec_cal(acdb_get_calibration_t callback, int seen) {
    assert(callback == fake_cal && seen == fd && fcntl(fd, F_GETFD) != -1);
    ++sends; return send_result;
}
static int counted_close(int seen) { assert(seen == fd); ++closes; return close(seen); }
#define close counted_close
#define dlsym fake_lookup
#define ALOGE(...) ((void)0)
#include "checked_function.inc"
#undef close

int main(void) {
    audio_extn_hwdep_cal_send(-1, NULL);
    assert(!lookups && !sends && !closes);
    missing = 1;
    audio_extn_hwdep_cal_send(0, NULL);
    if (closes != 1) { close(fd); puts("missing symbol: expected one close"); return 1; }
    assert(lookups == 1 && !sends && fcntl(fd, F_GETFD) == -1 && errno == EBADF);
    missing = 0;
    for (send_result = 0; send_result >= -1; --send_result) {
        lookups = sends = closes = 0;
        audio_extn_hwdep_cal_send(0, NULL);
        assert(lookups == 1 && sends == 1 && closes == 1);
        assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
    }
    return 0;
}
