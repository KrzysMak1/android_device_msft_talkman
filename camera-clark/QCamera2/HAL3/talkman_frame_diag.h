#ifndef TALKMAN_FRAME_DIAG_H
#define TALKMAN_FRAME_DIAG_H
#include <cutils/properties.h>
#include <pthread.h>
#include <string.h>
/* Bounded, opt-in read-only association logging. Numbers name their original
 * namespace. A driver-delivered buffer is not proof of ISP programming delay. */
static inline bool talkmanFrameDiagToken(char (&token)[PROPERTY_VALUE_MAX])
{
    property_get("persist.camera.talkman.framediag", token, "");
    const size_t n = strlen(token);
    if (!n || n > 60 || (n == 1 && token[0] == '0')) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = token[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static char previous[PROPERTY_VALUE_MAX];
    static unsigned reports;
    pthread_mutex_lock(&lock);
    if (strcmp(previous, token)) {
        memcpy(previous, token, n + 1);
        reports = 0;
    }
    const bool report = reports++ < 128;
    pthread_mutex_unlock(&lock);
    return report;
}
#endif
