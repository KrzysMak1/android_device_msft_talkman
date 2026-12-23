#include "talkman_wineis.h"
#include "talkman_wineis_observer.h"
#include "../talkman_diagpack.h"

#include <android/frameworks/sensorservice/1.0/ISensorManager.h>
#include <android/log.h>

#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <inttypes.h>
#include <mutex>
#include <new>
#include <pthread.h>
#include <time.h>

namespace {
using android::frameworks::sensorservice::V1_0::IEventQueue;
using android::frameworks::sensorservice::V1_0::IEventQueueCallback;
using android::frameworks::sensorservice::V1_0::ISensorManager;
using android::frameworks::sensorservice::V1_0::Result;
using android::hardware::Return;
using android::hardware::Void;
using android::hardware::sensors::V1_0::Event;
using android::hardware::sensors::V1_0::SensorInfo;
using android::hardware::sensors::V1_0::SensorType;
using android::sp;

#define EIS_LOG(...) __android_log_print(ANDROID_LOG_INFO, "TalkmanWinEIS", __VA_ARGS__)

TKD_WRITER(gGyroDiag, "gyro");

constexpr auto kType = SensorType::GYROSCOPE;
constexpr int kPeriodUs = 5000;
constexpr uint32_t kFps = 30;
constexpr int64_t kMaxWaitNs = 80000000;
constexpr int64_t kMaxDriverAgeNs = 250000000;

int64_t bootNow()
{
    timespec ts{};
    clock_gettime(CLOCK_BOOTTIME, &ts);
    return int64_t{ts.tv_sec} * 1000000000 + ts.tv_nsec;
}

struct Frame {
    wineis_observation info;
    uint64_t bounds[4];
    uint32_t serial;
};

class Observer final : public android::RefBase {
public:
    Observer(uint32_t width, uint32_t height)
    {
        wineis_init(&state_, width, height, width * 11 / 10, height * 11 / 10, 0.);
    }

    void recordGyro() { diag_ = true; } /* before the worker thread starts */

    void ingest(const Event& event)
    {
        if (event.sensorType != kType || event.timestamp <= 0)
            return;
        const float axes[3] = {event.u.vec3.x, event.u.vec3.y, event.u.vec3.z};
        if (diag_) {
            const tkd_gyro record{static_cast<uint64_t>(event.timestamp),
                    static_cast<uint64_t>(bootNow()) - tkd_clock(CLOCK_MONOTONIC),
                    {axes[0], axes[1], axes[2]}, 0};
            tkd_write(&gGyroDiag, TKD_GYRO, 0, &record, sizeof(record), nullptr, 0);
        }
        wineis_sample sample{};
        sample.ns = static_cast<uint64_t>(event.timestamp);
        for (unsigned i = 0; i < 3; ++i) {
            if (!std::isfinite(axes[i]) || std::abs(axes[i]) > 128.f)
                return;
            sample.rate[i] = static_cast<int32_t>(std::lround(axes[i] * 65536.f));
        }

        std::lock_guard<std::mutex> guard(lock_);
        if (stopped_ || (samples_ && sample.ns <= samplesRing_[(samples_ - 1) % samplesRing_.size()].ns))
            return;
        samplesRing_[samples_++ % samplesRing_.size()] = sample;
        wake_.notify_one();
    }

    void submit(const wineis_observation& info)
    {
        std::lock_guard<std::mutex> guard(lock_);
        const bool first = lastDriver_ == 0;
        const int64_t period = info.driver_ns - lastDriver_;
        lastDriver_ = info.driver_ns;
        Frame frame{info, {}, ++serial_};
        const int64_t age = info.monotonic_ns - info.driver_ns;
        const int64_t candidate = info.boottime_ns - age;
        const bool valid = info.driver_ns > 0 && age >= 0 && age <= kMaxDriverAgeNs &&
                candidate > 0 && info.exposure_ns >= 0 && info.exposure_ns <= 1000000000 &&
                (first || (period >= 25000000 && period <= 60000000));
        if (!valid || wineis_bounds(candidate, kFps, info.exposure_ns / 1e9f,
                                   previous3dr_, frame.bounds) != WINEIS_OK) {
            previous3dr_ = 0;
            EIS_LOG("WINEIS_WARP requestFrame=%u driverFrame=%u status=invalid_timing",
                    info.request_frame, info.driver_frame);
            return;
        }
        previous3dr_ = frame.bounds[3];
        if (write_ - read_ == pending_.size()) {
            EIS_LOG("WINEIS_WARP requestFrame=%u driverFrame=%u status=queue_full",
                    info.request_frame, info.driver_frame);
            return;
        }
        pending_[write_++ % pending_.size()] = frame;
        wake_.notify_one();
    }

    void stop()
    {
        std::lock_guard<std::mutex> guard(lock_);
        stopped_ = true;
        wake_.notify_one();
    }

    void run();

private:
    bool selectWindow(uint64_t start, uint64_t end, wineis_window& out) const
    {
        out.start_ns = start;
        out.end_ns = end;
        const uint64_t first = samples_ > samplesRing_.size() ? samples_ - samplesRing_.size() : 0;
        for (uint64_t i = first; i < samples_; ++i) {
            const wineis_sample& sample = samplesRing_[i % samplesRing_.size()];
            if (sample.ns <= start) {
                out.samples[0] = sample;
                out.count = 1;
                continue;
            }
            if (!out.count || out.count == WINEIS_MAX_SAMPLES ||
                    sample.ns - out.samples[out.count - 1].ns > 15000000)
                break;
            out.samples[out.count++] = sample;
            if (sample.ns >= end)
                return true;
        }
        return false;
    }

    void report(const Frame&, const wineis_window&, const wineis_window&, bool ready);

    wineis_state state_{};
    std::mutex lock_;
    std::condition_variable wake_;
    std::array<wineis_sample, 256> samplesRing_{};
    uint64_t samples_ = 0;
    std::array<Frame, 16> pending_{};
    uint64_t read_ = 0, write_ = 0, previous3dr_ = 0;
    uint32_t serial_ = 0;
    int64_t lastDriver_ = 0;
    bool stopped_ = false;
    bool diag_ = false;
};

class GyroCallback final : public IEventQueueCallback {
public:
    GyroCallback(const sp<Observer>& observer, int32_t handle)
        : observer_(observer), handle_(handle) {}

    Return<void> onEvent(const Event& event) override
    {
        if (event.sensorHandle == handle_)
            observer_->ingest(event);
        return Void();
    }

private:
    const sp<Observer> observer_;
    const int32_t handle_;
};

bool subscribe(const sp<Observer>& observer, sp<IEventQueue>& queue, int32_t& handle)
{
    auto manager = ISensorManager::tryGetService();
    if (!manager)
        return false;
    bool found = false;
    auto sensor = manager->getDefaultSensor(kType, [&](const SensorInfo& info, Result result) {
        found = result == Result::OK;
        handle = info.sensorHandle;
    });
    if (!sensor.isOk() || !found)
        return false;
    auto created = manager->createEventQueue(new GyroCallback(observer, handle),
        [&](const sp<IEventQueue>& resultQueue, Result result) {
            if (result == Result::OK)
                queue = resultQueue;
        });
    if (!created.isOk() || !queue)
        return false;
    auto enabled = queue->enableSensor(handle, kPeriodUs, 0);
    return enabled.isOk() && static_cast<Result>(enabled) == Result::OK;
}

void Observer::report(const Frame& frame, const wineis_window& rs, const wineis_window& dr,
                      bool ready)
{
    const auto& info = frame.info;
    const auto before = [](const wineis_window& w) { return w.count ? w.samples[0].ns : 0; };
    const auto after = [](const wineis_window& w) { return w.count ? w.samples[w.count - 1].ns : 0; };
    EIS_LOG("WINEIS_GYRO requestFrame=%u driverFrame=%u clock=boottime basis=driver_buffer"
            " rs=%" PRIu64 ":%" PRIu64 " rsSamples=%u@%" PRIu64 ":%" PRIu64
            " dr=%" PRIu64 ":%" PRIu64 " drSamples=%u@%" PRIu64 ":%" PRIu64 " covered=%d",
            info.request_frame, info.driver_frame,
            rs.start_ns, rs.end_ns, rs.count, before(rs), after(rs),
            dr.start_ns, dr.end_ns, dr.count, before(dr), after(dr), ready);
    wineis_result result{};
    const int rc = ready
            ? wineis_frame(&state_, frame.serial, info.exposure_ns / 1e9f, &rs, &dr, &result)
            : WINEIS_MISSING_WINDOW;
    if (rc) {
        EIS_LOG("WINEIS_WARP requestFrame=%u driverFrame=%u status=%d matrix=unavailable",
                info.request_frame, info.driver_frame, rc);
        return;
    }
    const float* m = result.matrix;
    EIS_LOG("WINEIS_WARP requestFrame=%u driverFrame=%u serial=%u source=shadow axes=android"
            " warmup=%d stationary=%d narrowed=%d held=%d"
            " matrix=%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g",
            info.request_frame, info.driver_frame, frame.serial, frame.serial <= 15,
            result.stationary, result.narrowed, result.held,
            m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);
}

void Observer::run()
{
    sp<IEventQueue> queue;
    int32_t handle = 0;
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (stopped_)
            return;
    }
    const bool enabled = subscribe(sp<Observer>::fromExisting(this), queue, handle);
    EIS_LOG("WINEIS_SENSOR enabled=%d periodUs=%d", enabled, kPeriodUs);
    std::unique_lock<std::mutex> lock(lock_);
    while (!stopped_) {
        if (read_ == write_) {
            wake_.wait(lock);
            continue;
        }
        const Frame frame = pending_[read_ % pending_.size()];
        const int64_t remaining = kMaxWaitNs - (bootNow() - frame.info.boottime_ns);
        if (enabled && remaining > 0 && (!samples_ ||
                samplesRing_[(samples_ - 1) % samplesRing_.size()].ns < frame.bounds[1])) {
            wake_.wait_for(lock, std::chrono::nanoseconds(remaining));
            continue;
        }
        wineis_window rs{}, dr{};
        const bool rsReady = selectWindow(frame.bounds[0], frame.bounds[1], rs);
        const bool drReady = selectWindow(frame.bounds[2], frame.bounds[3], dr);
        ++read_;
        lock.unlock();
        report(frame, rs, dr, rsReady && drReady);
        lock.lock();
    }
    lock.unlock();
    if (queue)
        (void)queue->disableSensor(handle).isOk();
}

void* sensorWorker(void* data)
{
    auto* observer = static_cast<Observer*>(data);
    observer->run();
    observer->decStrong(observer);
    return nullptr;
}
}  // namespace

static void* startObserver(uint32_t width, uint32_t height, bool diag)
{
    auto* observer = new (std::nothrow) Observer(width, height);
    if (!observer)
        return nullptr;
    if (diag)
        observer->recordGyro();
    observer->incStrong(nullptr);
    observer->incStrong(observer);
    pthread_t thread;
    if (pthread_create(&thread, nullptr, sensorWorker, observer)) {
        observer->decStrong(observer);
        observer->decStrong(nullptr);
        return nullptr;
    }
    pthread_detach(thread);
    return observer;
}

extern "C" __attribute__((visibility("default")))
void* wineis_observer_open(uint32_t width, uint32_t height)
{
    if (!((width == 1920 && height == 1080) || (width == 1280 && height == 720)))
        return nullptr;
    return startObserver(width, height, false);
}

/* W13b re16.diagpack: gyroscope samples only, for any stream size. No frames
 * are submitted, so no warp is computed. Close with wineis_observer_close. */
extern "C" __attribute__((visibility("default")))
void* wineis_observer_open_diag(void)
{
    return startObserver(1920, 1080, true);
}

extern "C" __attribute__((visibility("default")))
void wineis_observer_submit(void* observer, const wineis_observation* frame)
{
    static_cast<Observer*>(observer)->submit(*frame);
}

extern "C" __attribute__((visibility("default")))
void wineis_observer_close(void* observer)
{
    auto* session = static_cast<Observer*>(observer);
    session->stop();
    session->decStrong(nullptr);
}
