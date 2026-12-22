#include "af_posture.h"

#include <android/frameworks/sensorservice/1.0/ISensorManager.h>
#include <android/log.h>
#include <hidl/HidlTransportSupport.h>

#include <mutex>
#include <pthread.h>
#include <poll.h>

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

constexpr auto kType = SensorType::ACCELEROMETER;
constexpr int kPeriodUs = 20000;
constexpr uint64_t kLeaseUs = 1500000;
constexpr uint64_t kReconnectUs = 1000000;

std::mutex lock;
uint64_t lastRequest;
uint64_t generation;
bool running;
af_posture_sample latest;

class EventCallback final : public IEventQueueCallback {
public:
    EventCallback(uint64_t subscription, int32_t handle)
        : subscription_(subscription), handle_(handle) {}

    Return<void> onEvent(const Event& event) override
    {
        if (event.sensorType != kType || event.sensorHandle != handle_ || event.timestamp <= 0)
            return Void();
        const auto us = static_cast<uint64_t>(event.timestamp) / 1000;
        if (!af_posture_fresh(us, af_posture_now_us()))
            return Void();
        std::lock_guard<std::mutex> guard(lock);
        if (subscription_ == generation && us > latest.time_us)
            latest = {us, {event.u.vec3.x, event.u.vec3.y, event.u.vec3.z}};
        return Void();
    }

private:
    const uint64_t subscription_;
    const int32_t handle_;
};

bool subscribe(uint64_t subscription, sp<IEventQueue>& queue, int32_t& handle)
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

    const auto created = manager->createEventQueue(new EventCallback(subscription, handle),
        [&](const sp<IEventQueue>& resultQueue, Result result) {
            if (result == Result::OK)
                queue = resultQueue;
        });
    if (!created.isOk() || !queue)
        return false;
    const auto enabled = queue->enableSensor(handle, kPeriodUs, 0);
    return enabled.isOk() && static_cast<Result>(enabled) == Result::OK;
}

void* reader(void*)
{
    pollfd binder{android::hardware::setupTransportPolling(), POLLIN, 0};
    for (;;) {
        uint64_t subscription;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (!lastRequest || af_posture_now_us() - lastRequest > kLeaseUs) {
                running = false;
                latest = {};
                return nullptr;
            }
            subscription = ++generation;
        }
        sp<IEventQueue> queue;
        int32_t handle = 0;
        const bool enabled = subscribe(subscription, queue, handle);
        __android_log_print(ANDROID_LOG_INFO, "TalkmanWindowsAF",
                            "AF_POSTURE_SENSOR enabled=%d periodUs=%d", enabled, kPeriodUs);
        const uint64_t start = af_posture_now_us();
        for (;;) {
            if (poll(&binder, 1, 100) > 0 && (binder.revents & POLLIN))
                (void)android::hardware::handleTransportPoll(binder.fd);
            std::lock_guard<std::mutex> guard(lock);
            const uint64_t now = af_posture_now_us();
            const uint64_t newest = latest.time_us ? latest.time_us : start;
            if (subscription != generation || now - lastRequest > kLeaseUs ||
                now - newest > kReconnectUs) {
                ++generation;
                latest = {};
                break;
            }
        }
        if (enabled)
            (void)queue->disableSensor(handle).isOk();
    }
}
}  // namespace

extern "C" void af_posture_read(af_posture_sample* sample)
{
    std::lock_guard<std::mutex> guard(lock);
    lastRequest = af_posture_now_us();
    *sample = latest;
    if (running)
        return;
    pthread_t thread;
    if (!pthread_create(&thread, nullptr, reader, nullptr)) {
        running = true;
        pthread_detach(thread);
    }
}

extern "C" void af_posture_stop()
{
    std::lock_guard<std::mutex> guard(lock);
    lastRequest = 0;
    ++generation;
    latest = {};
}
