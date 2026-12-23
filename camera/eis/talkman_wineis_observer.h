#ifndef TALKMAN_WINEIS_OBSERVER_H
#define TALKMAN_WINEIS_OBSERVER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t request_frame, driver_frame;
    int64_t capture_ns, driver_ns, exposure_ns, skew_ns;
    int64_t monotonic_ns, boottime_ns;
} wineis_observation;

/* These entry points copy data only. The worker owns the sensor subscription
 * and its shutdown. Keep the module resident until process exit. */
void *wineis_observer_open(uint32_t width, uint32_t height);
void wineis_observer_submit(void *observer, const wineis_observation *frame);
void wineis_observer_close(void *observer);
/* Gyroscope recording for re16.diagpack; null when unavailable. */
void *wineis_observer_open_diag(void);

#ifdef __cplusplus
}
#endif

#endif
