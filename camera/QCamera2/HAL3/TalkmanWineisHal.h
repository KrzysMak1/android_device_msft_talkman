#ifndef TALKMAN_WINEIS_HAL_H
#define TALKMAN_WINEIS_HAL_H

#include "../../eis/talkman_wineis_observer.h"

#include <cutils/properties.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <log/log.h>
#include <string.h>
#include <time.h>

namespace qcamera {

inline bool talkmanWineisEnabled()
{
    char value[PROPERTY_VALUE_MAX];
    property_get("persist.camera.talkman.wineis", value, "0");
    return strcmp(value, "1") == 0;
}

/* W13b re16.diagpack: gyroscope samples into diag/gyro-*.tkdg while streams of
 * the rear camera are configured. Independent of the wineis property. */
class TalkmanGyroDiag {
public:
    ~TalkmanGyroDiag() { stop(); }

    void start(bool enabled)
    {
        if (!enabled) {
            stop();
            return;
        }
        if (observer_)
            return;
        lib_ = lib_ ? lib_ : dlopen("libtalkman_wineis_observer.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib_)
            return;
        auto open = reinterpret_cast<decltype(&wineis_observer_open_diag)>(
                dlsym(lib_, "wineis_observer_open_diag"));
        observer_ = open ? open() : nullptr;
    }

    void stop()
    {
        if (!observer_)
            return;
        auto close = reinterpret_cast<decltype(&wineis_observer_close)>(
                dlsym(lib_, "wineis_observer_close"));
        if (close)
            close(observer_);
        observer_ = nullptr;
    }

private:
    void* lib_ = nullptr; /* never closed: the sensor worker may outlive us */
    void* observer_ = nullptr;
};

class TalkmanWineisHal {
public:
    ~TalkmanWineisHal() { stop(); }

    void configure(bool enabled, uint32_t width, uint32_t height)
    {
        stop();
        enabled_ = enabled;
        eligible_ = enabled && ((width == 1920 && height == 1080) ||
                               (width == 1280 && height == 720));
        width_ = width;
        height_ = height;
    }

    bool enabled() const { return enabled_; }

    void start()
    {
        if (!eligible_ || attempted_)
            return;
        attempted_ = true;
        const auto& api = observerApi();
        if (api.open && api.submit && api.close)
            observer_ = api.open(width_, height_);
        ALOGI("WINEIS_CONFIG shadow=%s rate=30 expected=%ux%u ispOverscan=unavailable",
                observer_ ? "starting" : "unavailable", width_ * 11 / 10, height_ * 11 / 10);
    }

    void stop()
    {
        if (observer_) {
            observerApi().close(observer_);
            observer_ = nullptr;
        }
        attempted_ = false;
    }

    void observe(uint32_t request, uint32_t driver, int64_t capture, const timespec& ts,
                 int64_t exposure, int64_t skew)
    {
        const int64_t before = now(CLOCK_MONOTONIC);
        const int64_t boot = now(CLOCK_BOOTTIME);
        const int64_t after = now(CLOCK_MONOTONIC);
        const wineis_observation frame{request, driver, capture,
                int64_t{ts.tv_sec} * 1000000000 + ts.tv_nsec,
                exposure, skew, before + (after - before) / 2, boot};
        ALOGI("WINEIS_SYNC requestFrame=%u driverFrame=%u captureNs=%" PRId64
                " driverNs=%" PRId64 " exposureNs=%" PRId64 " skewNs=%" PRId64
                " monoNs=%" PRId64 " bootNs=%" PRId64 " clockReadSpanNs=%" PRId64,
                request, driver, capture, frame.driver_ns, exposure, skew,
                frame.monotonic_ns, boot, after - before);
        if (observer_)
            observerApi().submit(observer_, &frame);
    }

private:
    struct Api {
        decltype(&wineis_observer_open) open;
        decltype(&wineis_observer_submit) submit;
        decltype(&wineis_observer_close) close;
    };

    static const Api& observerApi()
    {
        static const Api api = [] {
            void* lib = dlopen("libtalkman_wineis_observer.so", RTLD_NOW | RTLD_LOCAL);
            if (!lib) {
                ALOGI("WINEIS_CONFIG observerLoadError=%s", dlerror());
                return Api{};
            }
            // The async sensor worker can outlive the Camera3 session.
            return Api{
                reinterpret_cast<decltype(Api::open)>(dlsym(lib, "wineis_observer_open")),
                reinterpret_cast<decltype(Api::submit)>(dlsym(lib, "wineis_observer_submit")),
                reinterpret_cast<decltype(Api::close)>(dlsym(lib, "wineis_observer_close"))
            };
        }();
        return api;
    }

    static int64_t now(clockid_t clock)
    {
        timespec ts{};
        clock_gettime(clock, &ts);
        return int64_t{ts.tv_sec} * 1000000000 + ts.tv_nsec;
    }

    void* observer_ = nullptr;
    uint32_t width_ = 0, height_ = 0;
    bool enabled_ = false, eligible_ = false, attempted_ = false;
};

}  // namespace qcamera
#endif
