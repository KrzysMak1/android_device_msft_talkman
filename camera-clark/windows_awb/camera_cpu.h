#ifndef TALKMAN_CAMERA_CPU_H
#define TALKMAN_CAMERA_CPU_H

#include <stdint.h>

/* Clark cam_types.h MAX_NUM_STREAMS. A port can outlive a session.
 * The upper half is the session, the lower half identifies the stream. */
struct talkman_cpu_port {
    uint32_t ids[8];
    unsigned count;
};

static inline void talkman_cpu_event(struct talkman_cpu_port *port, uint32_t id, int start)
{
    if (start && port->count && (port->ids[0] >> 16) != (id >> 16))
        port->count = 0;
    for (unsigned i = 0; i < port->count; ++i) {
        if (port->ids[i] == id) {
            if (!start)
                port->ids[i] = port->ids[--port->count];
            return;
        }
    }
    if (start && port->count < sizeof(port->ids) / sizeof(port->ids[0]))
        port->ids[port->count++] = id;
}

/* Called only at stream transitions under the AWB port lock. The daemon
 * publishes state, never a PID or CPU mask. Only init modifies cpusets. */
static inline void talkman_cpu_streams(unsigned streams)
{
    static int published;
    int active = streams != 0;
    if (published == active)
        return;
    if (active) {
        char enabled[PROP_VALUE_MAX] = {0};
        __system_property_get("persist.vendor.camera.talkman.re16.camcpu", enabled);
        if (strcmp(enabled, "1"))
            return;
    }
    int rc = __system_property_set("vendor.camera.talkman.streaming", active ? "1" : "0");
    if (!rc)
        published = active;
    LOG("RE16_CAMCPU streams=%u active=%d rc=%d", streams, active, rc);
}
#endif
