#include "af_posture.h"
#include "../talkman_camsched.h"

#include <android/frameworks/sensorservice/1.0/ISensorManager.h>
#include <android/log.h>
#include <hidl/HidlTransportSupport.h>

#include <condition_variable>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/system_properties.h>
#include <unistd.h>

namespace {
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
using android::sp;
using android::wp;

constexpr auto kType = SensorType::ACCELEROMETER;
constexpr int kPeriodUs = 20000;
constexpr uint64_t kLeaseUs = 1500000;
constexpr uint64_t kReconnectUs = 1000000;

std::mutex lock;
std::condition_variable wakeCv;
uint64_t lastRequest;
uint64_t generation;
uint64_t minSampleUs;
bool running;
bool parked;
bool joinable;
bool shuttingDown;
bool serviceDead;
pthread_t workerThread;
int wakeFd = -1;
af_posture_sample latest;

bool keepEnabled()
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(AF_POSTURE_KEEP_PROPERTY, value);
    return !strcmp(value, "1");
}

bool leaseExpired(uint64_t now, uint64_t req)
{
    return !req || (now >= req && now - req > kLeaseUs);
}

void advanceFloorLocked(uint64_t now)
{
    if (latest.time_us >= minSampleUs)
        minSampleUs = latest.time_us + 1;
    if (now > minSampleUs)
        minSampleUs = now;
}

void signalWakeLocked()
{
    wakeCv.notify_one();
    if (wakeFd >= 0) {
        const uint64_t one = 1;
        const ssize_t r = write(wakeFd, &one, sizeof(one));
        (void)r;
    }
}

void drainWakeFd(int fd)
{
    if (fd < 0)
        return;
    uint64_t count = 0;
    while (read(fd, &count, sizeof(count)) > 0) {}
}

class EventCallback final : public IEventQueueCallback {
public:
    EventCallback(uint64_t subscription, int32_t handle, uint64_t floorUs)
        : subscription_(subscription), handle_(handle), floorUs_(floorUs) {}

    Return<void> onEvent(const Event& event) override
    {
        if (event.sensorType != kType || event.sensorHandle != handle_ || event.timestamp <= 0)
            return Void();
        const auto us = static_cast<uint64_t>(event.timestamp) / 1000;
        if (!af_posture_fresh(us, af_posture_now_us()))
            return Void();
        std::lock_guard<std::mutex> guard(lock);
        if (subscription_ == generation && us >= floorUs_ && us > latest.time_us)
            latest = {us, {event.u.vec3.x, event.u.vec3.y, event.u.vec3.z}};
        return Void();
    }

private:
    const uint64_t subscription_;
    const int32_t handle_;
    const uint64_t floorUs_;
};

class DeathRecipient final : public hidl_death_recipient {
public:
    void serviceDied(uint64_t cookie, const wp<IBase>&) override
    {
        std::lock_guard<std::mutex> guard(lock);
        if (cookie == generation) {
            serviceDead = true;
            latest = {};
            signalWakeLocked();
        }
    }
};

bool subscribe(uint64_t subscription, uint64_t floorUs, bool watchDeath,
               sp<IEventQueue>& queue, sp<DeathRecipient>& death, int32_t& handle)
{
    auto manager = ISensorManager::tryGetService();
    if (!manager)
        return false;
    bool found = false;
    const auto sensor = manager->getDefaultSensor(kType, [&](const SensorInfo& info, Result result) {
        found = result == Result::OK;
        handle = info.sensorHandle;
    });
    if (!sensor.isOk() || !found)
        return false;

    const auto created = manager->createEventQueue(
        new EventCallback(subscription, handle, floorUs),
        [&](const sp<IEventQueue>& resultQueue, Result result) {
            if (result == Result::OK)
                queue = resultQueue;
        });
    if (!created.isOk() || !queue)
        return false;
    if (watchDeath) {
        death = new DeathRecipient();
        const auto linked = queue->linkToDeath(death, subscription);
        if (!linked.isOk() || !static_cast<bool>(linked)) {
            death.clear();
            queue.clear();
            return false;
        }
    }
    const auto enabled = queue->enableSensor(handle, kPeriodUs, 0);
    return enabled.isOk() && static_cast<Result>(enabled) == Result::OK;
}

void* reader(void*)
{
    // NOT 1:1 with Windows: keep non-3A posture/Binder threads at nice 0 when
    // persist.vendor.camera.talkman.re16.camsched=1 raises the AF frame thread.
    (void)talkman_camsched_reset_helper_thread();
    const int binderFd = android::hardware::setupTransportPolling();
    for (;;) {
        uint64_t subscription = 0;
        uint64_t floorUs = 0;
        int localWakeFd = -1;
        bool watchDeath = false;
        {
            std::unique_lock<std::mutex> guard(lock);
            for (;;) {
                const bool keep = keepEnabled();
                const uint64_t now = af_posture_now_us();
                const bool expired = leaseExpired(now, lastRequest);
                if (shuttingDown || (expired && !(keep && joinable))) {
                    running = false;
                    parked = false;
                    latest = {};
                    if (joinable && !shuttingDown) {
                        pthread_detach(pthread_self());
                        joinable = false;
                    }
                    return nullptr;
                }
                if (!expired) {
                    subscription = ++generation;
                    serviceDead = false;
                    watchDeath = keep && joinable;
                    floorUs = watchDeath ? minSampleUs : 0;
                    localWakeFd = watchDeath ? wakeFd : -1;
                    parked = false;
                    break;
                }
                // NOT 1:1 with Windows: keep the Binder reader thread parked
                // (sensor disabled, no wake-ups, no CPU) across focus sessions
                // so thread teardown does not walk binder_free_thread each time.
                advanceFloorLocked(now);
                latest = {};
                parked = true;
                wakeCv.wait(guard, [] {
                    if (shuttingDown)
                        return true;
                    if (!keepEnabled())
                        return true;
                    return !leaseExpired(af_posture_now_us(), lastRequest);
                });
                parked = false;
            }
        }

        if (localWakeFd >= 0)
            drainWakeFd(localWakeFd);

        sp<IEventQueue> queue;
        sp<DeathRecipient> death;
        int32_t handle = 0;
        const bool enabled = subscribe(subscription, floorUs, watchDeath, queue, death, handle);
        __android_log_print(ANDROID_LOG_INFO, "TalkmanWindowsAF",
                            "AF_POSTURE_SENSOR enabled=%d periodUs=%d", enabled, kPeriodUs);
        const uint64_t start = af_posture_now_us();
        for (;;) {
            {
                std::lock_guard<std::mutex> guard(lock);
                const uint64_t now = af_posture_now_us();
                const uint64_t newest = latest.time_us ? latest.time_us : start;
                if (shuttingDown || (enabled && serviceDead) || subscription != generation ||
                    leaseExpired(now, lastRequest) ||
                    (now >= newest && now - newest > kReconnectUs)) {
                    if (watchDeath)
                        advanceFloorLocked(now);
                    ++generation;
                    latest = {};
                    break;
                }
            }
            pollfd fds[2] = {
                {binderFd, POLLIN, 0},
                {localWakeFd, POLLIN, 0},
            };
            const nfds_t nfds = (localWakeFd >= 0) ? 2 : 1;
            if (poll(fds, nfds, 100) > 0) {
                if (binderFd >= 0 && (fds[0].revents & POLLIN))
                    (void)android::hardware::handleTransportPoll(binderFd);
                if (nfds == 2 && (fds[1].revents & POLLIN))
                    drainWakeFd(localWakeFd);
            }
        }
        if (queue && death)
            (void)queue->unlinkToDeath(death).isOk();
        if (enabled && queue)
            (void)queue->disableSensor(handle).isOk();
        queue.clear();
        death.clear();
    }
}

struct ShutdownGuard {
    ~ShutdownGuard() { af_posture_shutdown(); }
} shutdownGuard;
}  // namespace

extern "C" void af_posture_read(af_posture_sample* sample)
{
    const bool keep = keepEnabled();
    std::lock_guard<std::mutex> guard(lock);
    if (shuttingDown) {
        *sample = {};
        return;
    }
    const uint64_t now = af_posture_now_us();
    bool startedNewSession = false;
    if (keep && leaseExpired(now, lastRequest)) {
        advanceFloorLocked(now);
        latest = {};
        ++generation;
        startedNewSession = true;
    }
    lastRequest = now ? now : 1;
    *sample = latest;
    if (running) {
        if (keep && (parked || startedNewSession))
            signalWakeLocked();
        return;
    }
    if (keep && wakeFd < 0)
        wakeFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    pthread_t thread;
    if (!pthread_create(&thread, nullptr, reader, nullptr)) {
        running = true;
        if (keep) {
            workerThread = thread;
            joinable = true;
        } else {
            pthread_detach(thread);
        }
    }
}

extern "C" void af_posture_stop()
{
    const bool keep = keepEnabled();
    std::lock_guard<std::mutex> guard(lock);
    if (keep)
        advanceFloorLocked(af_posture_now_us());
    lastRequest = 0;
    ++generation;
    latest = {};
    if (running && joinable)
        signalWakeLocked();
}

extern "C" void af_posture_shutdown()
{
    pthread_t thread{};
    bool shouldJoin = false;
    {
        std::lock_guard<std::mutex> guard(lock);
        shuttingDown = true;
        lastRequest = 0;
        ++generation;
        latest = {};
        if (joinable) {
            thread = workerThread;
            joinable = false;
            shouldJoin = true;
        }
        signalWakeLocked();
    }
    if (shouldJoin)
        pthread_join(thread, nullptr);
    std::lock_guard<std::mutex> guard(lock);
    if (!running && wakeFd >= 0) {
        close(wakeFd);
        wakeFd = -1;
    }
    shuttingDown = false;
}
