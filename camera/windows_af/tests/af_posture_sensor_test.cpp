// Host test of the REAL production device/camera/windows_af/af_posture_sensor.cpp
// with a fake HIDL sensor queue and fake binder transport polling.
// Run via: sh device/camera/windows_af/tests/run_posture_test.sh

#include "af_posture.h"

#include <android/frameworks/sensorservice/1.0/ISensorManager.h>
#include <hidl/HidlTransportSupport.h>
#include <sys/system_properties.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <sys/eventfd.h>
#include <thread>
#include <unistd.h>
#include <vector>

using android::sp;
using android::wp;
using android::frameworks::sensorservice::V1_0::IEventQueue;
using android::frameworks::sensorservice::V1_0::IEventQueueCallback;
using android::frameworks::sensorservice::V1_0::ISensorManager;
using android::frameworks::sensorservice::V1_0::Result;
using android::hardware::Return;
using android::hardware::Void;
using android::hardware::hidl_death_recipient;
using android::hardware::sensors::V1_0::Event;
using android::hardware::sensors::V1_0::SensorInfo;
using android::hardware::sensors::V1_0::SensorType;
using android::hidl::base::V1_0::IBase;

namespace {

int gFailures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            ++gFailures;                                                     \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                                 \
    do {                                                                               \
        const long long va = static_cast<long long>(a), vb = static_cast<long long>(b); \
        if (va != vb) {                                                                \
            fprintf(stderr, "%s:%d: %s = %lld, expected %s = %lld\n", __FILE__,        \
                    __LINE__, #a, va, #b, vb);                                         \
            ++gFailures;                                                               \
        }                                                                              \
    } while (0)

// Thread-safe fake property store.
std::mutex gPropLock;
std::map<std::string, std::string> gProps;

void setProp(const char* name, const char* value) {
    std::lock_guard<std::mutex> guard(gPropLock);
    gProps[name] = value;
}

class FakeEventQueue;

// Global fake Binder + SensorService harness.
struct Harness {
    std::mutex lock;
    std::condition_variable cv;
    int binderEventFd = -1;
    std::deque<std::function<void()>> binderTasks;

    int setupPollingCount = 0;
    int handlePollCount = 0;
    std::set<pthread_t> pollingThreads;

    int createQueueCount = 0;
    int enableCount = 0;
    int disableCount = 0;
    int activeEnabled = 0;
    int activeQueues = 0;
    int linkDeathCount = 0;
    int unlinkDeathCount = 0;

    bool serviceDown = false;
    int failTryGetCount = 0;

    sp<IEventQueueCallback> latestCallback;
    sp<IEventQueueCallback> previousCallback;
    FakeEventQueue* latestQueue = nullptr;

    void reset() {
        std::lock_guard<std::mutex> guard(lock);
        if (binderEventFd >= 0) {
            close(binderEventFd);
            binderEventFd = -1;
        }
        binderTasks.clear();
        setupPollingCount = 0;
        handlePollCount = 0;
        pollingThreads.clear();
        createQueueCount = 0;
        enableCount = 0;
        disableCount = 0;
        activeEnabled = 0;
        activeQueues = 0;
        linkDeathCount = 0;
        unlinkDeathCount = 0;
        serviceDown = false;
        failTryGetCount = 0;
        latestCallback.clear();
        previousCallback.clear();
        latestQueue = nullptr;
    }

    void postBinderTaskLocked(std::function<void()> task) {
        binderTasks.push_back(std::move(task));
        if (binderEventFd >= 0) {
            const uint64_t one = 1;
            const ssize_t r = write(binderEventFd, &one, sizeof(one));
            (void)r;
        }
    }

    bool waitFor(std::function<bool()> pred, int timeoutMs = 2000) {
        std::unique_lock<std::mutex> guard(lock);
        return cv.wait_for(guard, std::chrono::milliseconds(timeoutMs), pred);
    }
} gHarness;

class FakeEventQueue final : public IEventQueue {
public:
    explicit FakeEventQueue(const sp<IEventQueueCallback>& cb) : cb_(cb) {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        ++gHarness.activeQueues;
        gHarness.previousCallback = gHarness.latestCallback;
        gHarness.latestCallback = cb;
        gHarness.latestQueue = this;
        gHarness.cv.notify_all();
    }

    ~FakeEventQueue() override {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        --gHarness.activeQueues;
        if (gHarness.latestQueue == this)
            gHarness.latestQueue = nullptr;
        gHarness.cv.notify_all();
    }

    Return<Result> enableSensor(int32_t handle, int32_t, int64_t) override {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        if (dead_ || gHarness.serviceDown)
            return Return<Result>(Result::UNKNOWN_ERROR, false);
        handle_ = handle;
        if (!enabled_) {
            enabled_ = true;
            ++gHarness.enableCount;
            ++gHarness.activeEnabled;
        }
        gHarness.cv.notify_all();
        return Return<Result>(Result::OK, true);
    }

    Return<Result> disableSensor(int32_t) override {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        if (enabled_) {
            enabled_ = false;
            ++gHarness.disableCount;
            --gHarness.activeEnabled;
        }
        gHarness.cv.notify_all();
        if (dead_ || gHarness.serviceDown)
            return Return<Result>(Result::UNKNOWN_ERROR, false);
        return Return<Result>(Result::OK, true);
    }

    Return<bool> linkToDeath(const sp<hidl_death_recipient>& recipient,
                             uint64_t cookie) override {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        if (dead_ || gHarness.serviceDown)
            return Return<bool>(false, false);
        death_ = recipient;
        cookie_ = cookie;
        ++gHarness.linkDeathCount;
        gHarness.cv.notify_all();
        return Return<bool>(true, true);
    }

    Return<bool> unlinkToDeath(const sp<hidl_death_recipient>& recipient) override {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        if (death_.get() == recipient.get())
            death_.clear();
        ++gHarness.unlinkDeathCount;
        gHarness.cv.notify_all();
        return Return<bool>(true, !dead_);
    }

    void triggerDeathLocked() {
        dead_ = true;
        if (enabled_) {
            enabled_ = false;
            ++gHarness.disableCount;
            --gHarness.activeEnabled;
        }
        sp<hidl_death_recipient> recipient = death_;
        uint64_t cookie = cookie_;
        death_.clear();
        if (recipient) {
            gHarness.postBinderTaskLocked([recipient, cookie] {
                recipient->serviceDied(cookie, wp<IBase>());
            });
        }
        gHarness.cv.notify_all();
    }

    sp<IEventQueueCallback> callback() const { return cb_; }

private:
    sp<IEventQueueCallback> cb_;
    sp<hidl_death_recipient> death_;
    uint64_t cookie_ = 0;
    int32_t handle_ = 0;
    bool enabled_ = false;
    bool dead_ = false;
};

class FakeSensorManager final : public ISensorManager {
public:
    Return<void> getDefaultSensor(SensorType type, getDefaultSensor_cb cb) override {
        SensorInfo info;
        info.sensorHandle = 42;
        if (type == SensorType::ACCELEROMETER)
            cb(info, Result::OK);
        else
            cb(info, Result::UNKNOWN_ERROR);
        return Void();
    }

    Return<void> createEventQueue(const sp<IEventQueueCallback>& callback,
                                  createEventQueue_cb cb) override {
        sp<IEventQueue> q;
        {
            std::lock_guard<std::mutex> guard(gHarness.lock);
            if (gHarness.serviceDown) {
                cb(nullptr, Result::UNKNOWN_ERROR);
                return Return<void>(false);
            }
            ++gHarness.createQueueCount;
        }
        q = new FakeEventQueue(callback);
        cb(q, Result::OK);
        return Void();
    }
};

Event makeAccelEvent(uint64_t timeUs, float x, float y, float z, int32_t handle = 42) {
    Event ev{};
    ev.timestamp = static_cast<int64_t>(timeUs) * 1000LL;
    ev.sensorHandle = handle;
    ev.sensorType = SensorType::ACCELEROMETER;
    ev.u.vec3 = {x, y, z};
    return ev;
}

void pushEventToCallback(const sp<IEventQueueCallback>& cb, const Event& ev) {
    std::lock_guard<std::mutex> guard(gHarness.lock);
    if (!cb) return;
    gHarness.postBinderTaskLocked([cb, ev] { (void)cb->onEvent(ev); });
}

void pushEventLatest(const Event& ev) {
    sp<IEventQueueCallback> cb;
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        cb = gHarness.latestCallback;
    }
    pushEventToCallback(cb, ev);
}

bool waitSample(af_posture_sample* out, uint64_t minTimeUs, int timeoutMs = 1500) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        af_posture_read(out);
        if (out->time_us >= minTimeUs)
            return true;
        usleep(2000);
    }
    return false;
}

// 1. Failing case / gate-off parity: with posturekeep unset, every session
// spawns and destroys a brand-new reader thread (walking binder thread exit).
void testOffModeSpawnsThreadPerSession() {
    gHarness.reset();
    setProp(AF_POSTURE_KEEP_PROPERTY, "");

    af_posture_sample s{};
    af_posture_read(&s);
    CHECK(gHarness.waitFor([] { return gHarness.enableCount == 1; }));
    const uint64_t t1 = af_posture_now_us();
    pushEventLatest(makeAccelEvent(t1, 0.0f, 0.0f, -9.80665f));
    CHECK(waitSample(&s, t1));
    af_posture_stop();
    CHECK(gHarness.waitFor([] { return gHarness.disableCount == 1 && gHarness.activeQueues == 0; }));
    // Give the detached thread time to return and set running = false.
    usleep(50000);

    af_posture_read(&s);
    CHECK(gHarness.waitFor([] { return gHarness.enableCount == 2; }));
    af_posture_stop();
    CHECK(gHarness.waitFor([] { return gHarness.disableCount == 2 && gHarness.activeQueues == 0; }));
    usleep(50000);

    std::lock_guard<std::mutex> guard(gHarness.lock);
    CHECK_EQ(gHarness.setupPollingCount, 2);
}

// 2. Keep mode reuses a single thread across sessions and parks with zero
// wake-ups, sensor disabled, and zero queue references between sessions.
void testKeepModeReusesSingleThreadAndParks() {
    gHarness.reset();
    setProp(AF_POSTURE_KEEP_PROPERTY, "1");

    for (int session = 1; session <= 4; ++session) {
        af_posture_sample s{};
        af_posture_read(&s);
        CHECK_EQ(s.time_us, 0);  // clean start, never a sample from prior session
        CHECK(gHarness.waitFor([session] { return gHarness.enableCount == session; }));

        const uint64_t ts = af_posture_now_us();
        pushEventLatest(makeAccelEvent(ts, 0.1f * session, 0.0f, -9.8f));
        CHECK(waitSample(&s, ts));
        CHECK(fabsf(s.acceleration[0] - 0.1f * session) < 1e-4f);

        af_posture_stop();
        CHECK(gHarness.waitFor(
            [session] { return gHarness.disableCount == session && gHarness.activeQueues == 0; }));

        if (session == 1) {
            // Confirm parked thread does zero wake-ups while idle (350 ms > 3x poll timeout).
            int pollsBefore = 0;
            {
                std::lock_guard<std::mutex> guard(gHarness.lock);
                pollsBefore = gHarness.handlePollCount;
                CHECK_EQ(gHarness.activeEnabled, 0);
                CHECK_EQ(gHarness.activeQueues, 0);
            }
            usleep(350000);
            {
                std::lock_guard<std::mutex> guard(gHarness.lock);
                CHECK_EQ(gHarness.handlePollCount, pollsBefore);
                CHECK_EQ(gHarness.activeEnabled, 0);
                CHECK_EQ(gHarness.activeQueues, 0);
            }
        }
    }

    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        CHECK_EQ(gHarness.setupPollingCount, 1);
        CHECK_EQ(gHarness.pollingThreads.size(), 1);
        CHECK_EQ(gHarness.enableCount, 4);
        CHECK_EQ(gHarness.disableCount, 4);
    }

    af_posture_shutdown();
}

// 3. Stale sample protection: neither a late callback on Session 1's queue nor
// a cached old-timestamp sample delivered on Session 2's queue is accepted.
void testNoStaleSampleAcrossSessions() {
    gHarness.reset();
    setProp(AF_POSTURE_KEEP_PROPERTY, "1");

    af_posture_sample s{};
    af_posture_read(&s);
    CHECK(gHarness.waitFor([] { return gHarness.enableCount == 1; }));

    sp<IEventQueueCallback> cb1;
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        cb1 = gHarness.latestCallback;
    }

    const uint64_t t1 = af_posture_now_us();
    pushEventToCallback(cb1, makeAccelEvent(t1, 1.0f, 2.0f, -9.8f));
    CHECK(waitSample(&s, t1));
    CHECK(fabsf(s.acceleration[0] - 1.0f) < 1e-4f);

    af_posture_stop();
    CHECK(gHarness.waitFor([] { return gHarness.disableCount == 1 && gHarness.activeQueues == 0; }));
    usleep(5000);

    // Start Session 2.
    af_posture_read(&s);
    CHECK_EQ(s.time_us, 0);
    CHECK(gHarness.waitFor([] { return gHarness.enableCount == 2; }));

    sp<IEventQueueCallback> cb2;
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        cb2 = gHarness.latestCallback;
    }

    // (a) Late callback on Session 1's callback with a brand-new timestamp -> REJECTED.
    pushEventToCallback(cb1, makeAccelEvent(af_posture_now_us(), 7.0f, 7.0f, -9.8f));
    // (b) Cached/stale sample on Session 2's queue with Session 1's timestamp t1 -> REJECTED.
    pushEventToCallback(cb2, makeAccelEvent(t1, 8.0f, 8.0f, -9.8f));
    usleep(30000);
    af_posture_read(&s);
    CHECK_EQ(s.time_us, 0);

    // (c) Fresh Session 2 sample -> ACCEPTED.
    const uint64_t t2 = af_posture_now_us();
    pushEventToCallback(cb2, makeAccelEvent(t2, 3.0f, 4.0f, -9.8f));
    CHECK(waitSample(&s, t2));
    CHECK(fabsf(s.acceleration[0] - 3.0f) < 1e-4f);

    af_posture_shutdown();
}

// 4. Concurrent start/stop storms under TSan: single reader thread, balanced
// enable/disable, no races, healthy operation after the storm.
void testStartStopStorms() {
    gHarness.reset();
    setProp(AF_POSTURE_KEEP_PROPERTY, "1");

    std::atomic<bool> stopProducer{false};
    std::thread producer([&] {
        while (!stopProducer.load(std::memory_order_relaxed)) {
            sp<IEventQueueCallback> cb;
            {
                std::lock_guard<std::mutex> guard(gHarness.lock);
                cb = gHarness.latestCallback;
            }
            if (cb)
                pushEventToCallback(cb, makeAccelEvent(af_posture_now_us(), 0.0f, 0.0f, -9.8f));
            usleep(300);
        }
    });

    std::vector<std::thread> callers;
    for (int t = 0; t < 4; ++t) {
        callers.emplace_back([t] {
            for (int i = 0; i < 200; ++i) {
                if (((i + t) % 3) == 0) {
                    af_posture_stop();
                } else {
                    af_posture_sample s{};
                    af_posture_read(&s);
                }
                usleep(((i + t) % 4) * 150);
            }
        });
    }
    for (auto& th : callers) th.join();
    stopProducer.store(true, std::memory_order_relaxed);
    producer.join();

    af_posture_stop();
    CHECK(gHarness.waitFor(
        [] { return gHarness.activeEnabled == 0 && gHarness.activeQueues == 0; }));
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        CHECK_EQ(gHarness.setupPollingCount, 1);
        CHECK_EQ(gHarness.enableCount, gHarness.disableCount);
    }

    // Verify healthy session still works after the storm.
    af_posture_sample s{};
    const int beforeEnable = [&] {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        return gHarness.enableCount;
    }();
    af_posture_read(&s);
    CHECK(gHarness.waitFor([beforeEnable] { return gHarness.enableCount == beforeEnable + 1; }));
    const uint64_t ts = af_posture_now_us();
    pushEventLatest(makeAccelEvent(ts, 0.5f, -0.5f, -9.8f));
    CHECK(waitSample(&s, ts));
    CHECK(fabsf(s.acceleration[0] - 0.5f) < 1e-4f);

    af_posture_shutdown();
}

// 5. Sensor service death: detects death via hidl_death_recipient, clears stale
// sample, reconnects on the SAME reader thread once service returns, and exits
// backoff immediately if stopped while service is down.
void testSensorServiceDeathAndRecovery() {
    gHarness.reset();
    setProp(AF_POSTURE_KEEP_PROPERTY, "1");

    af_posture_sample s{};
    af_posture_read(&s);
    CHECK(gHarness.waitFor([] { return gHarness.enableCount == 1; }));

    const uint64_t t1 = af_posture_now_us();
    pushEventLatest(makeAccelEvent(t1, 1.0f, 0.0f, -9.8f));
    CHECK(waitSample(&s, t1));

    // Kill sensorservice while subscribed; fail 1 reconnect then recover.
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        gHarness.failTryGetCount = 1;
        CHECK(gHarness.latestQueue != nullptr);
        if (gHarness.latestQueue)
            gHarness.latestQueue->triggerDeathLocked();
    }

    // Wait for automatic reconnect after kReconnectUs backoff (<= 2s).
    CHECK(gHarness.waitFor([] { return gHarness.enableCount == 2; }, 2500));

    // Confirm same single thread and fresh samples flow again.
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        CHECK_EQ(gHarness.setupPollingCount, 1);
    }
    const uint64_t t2 = af_posture_now_us();
    pushEventLatest(makeAccelEvent(t2, 2.0f, 0.0f, -9.8f));
    CHECK(waitSample(&s, t2));
    CHECK(fabsf(s.acceleration[0] - 2.0f) < 1e-4f);

    // Now kill sensorservice permanently and call af_posture_stop() -> must park
    // immediately (not block for 1s reconnect backoff).
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        gHarness.serviceDown = true;
        if (gHarness.latestQueue)
            gHarness.latestQueue->triggerDeathLocked();
    }
    usleep(20000);
    const auto stopStart = std::chrono::steady_clock::now();
    af_posture_stop();
    CHECK(gHarness.waitFor([] { return gHarness.activeQueues == 0; }, 500));
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - stopStart)
                               .count();
    CHECK(elapsedMs < 400);

    af_posture_shutdown();
}

// 6. Process-exit shutdown while actively subscribed cleanly disables sensor
// and joins the reader thread.
void testShutdownWhileActive() {
    gHarness.reset();
    setProp(AF_POSTURE_KEEP_PROPERTY, "1");

    af_posture_sample s{};
    af_posture_read(&s);
    CHECK(gHarness.waitFor([] { return gHarness.enableCount == 1; }));
    af_posture_shutdown();

    std::lock_guard<std::mutex> guard(gHarness.lock);
    CHECK_EQ(gHarness.disableCount, 1);
    CHECK_EQ(gHarness.activeEnabled, 0);
    CHECK_EQ(gHarness.activeQueues, 0);
    CHECK_EQ(gHarness.setupPollingCount, 1);
}

}  // namespace

extern "C" int __system_property_get(const char* name, char* value) {
    std::lock_guard<std::mutex> guard(gPropLock);
    auto it = gProps.find(name);
    if (it == gProps.end()) {
        value[0] = '\0';
        return 0;
    }
    const size_t n = std::min<size_t>(it->second.size(), PROP_VALUE_MAX - 1);
    memcpy(value, it->second.data(), n);
    value[n] = '\0';
    return static_cast<int>(n);
}

namespace android {
namespace hardware {

int setupTransportPolling() {
    std::lock_guard<std::mutex> guard(gHarness.lock);
    ++gHarness.setupPollingCount;
    gHarness.pollingThreads.insert(pthread_self());
    if (gHarness.binderEventFd < 0)
        gHarness.binderEventFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    gHarness.cv.notify_all();
    return gHarness.binderEventFd;
}

status_t handleTransportPoll(int fd) {
    uint64_t v = 0;
    while (read(fd, &v, sizeof(v)) > 0) {}
    std::deque<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> guard(gHarness.lock);
        ++gHarness.handlePollCount;
        batch.swap(gHarness.binderTasks);
    }
    for (auto& fn : batch)
        fn();
    return 0;
}

}  // namespace hardware

namespace frameworks {
namespace sensorservice {
namespace V1_0 {

sp<ISensorManager> ISensorManager::tryGetService() {
    std::lock_guard<std::mutex> guard(gHarness.lock);
    if (gHarness.serviceDown)
        return nullptr;
    if (gHarness.failTryGetCount > 0) {
        --gHarness.failTryGetCount;
        return nullptr;
    }
    return new FakeSensorManager();
}

}  // namespace V1_0
}  // namespace sensorservice
}  // namespace frameworks
}  // namespace android

int main() {
    testOffModeSpawnsThreadPerSession();
    testKeepModeReusesSingleThreadAndParks();
    testNoStaleSampleAcrossSessions();
    testStartStopStorms();
    testSensorServiceDeathAndRecovery();
    testShutdownWhileActive();
    printf("6 posture sensor tests, %d failed checks\n", gFailures);
    return gFailures ? 1 : 0;
}
