// NOT 1:1 with Windows. Read-only HIDL adapter for Talkman's thermal zones.
#include "Sensors.h"

#include <android/hardware/thermal/2.0/IThermal.h>
#include <hidl/HidlTransportSupport.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace {
namespace v1 = android::hardware::thermal::V1_0;
using namespace android::hardware::thermal::V2_0;
using android::hardware::Return;
using android::hardware::Void;
using Callback = android::sp<IThermalChangedCallback>;
using Lock = std::lock_guard<std::mutex>;

const v1::ThermalStatus ok{v1::ThermalStatusCode::SUCCESS, ""};

v1::ThermalStatus failure(const char* message) {
    return {v1::ThermalStatusCode::FAILURE, message};
}

Temperature reading(const talkman::Sensor& s) {
    return {static_cast<TemperatureType>(s.kind), s.name, s.value,
            static_cast<ThrottlingSeverity>(s.level)};
}

class Thermal final : public IThermal {
    struct Listener {
        Callback callback;
        bool filter;
        TemperatureType type;
    };

    std::mutex mutex;
    talkman::Sensors sensors;
    std::vector<Listener> listeners;

    auto find(const Callback& callback) {
        return std::find_if(listeners.begin(), listeners.end(), [&](const Listener& l) {
            return android::hardware::interfacesEqual(callback, l.callback);
        });
    }

    talkman::Sensors snapshot() {
        Lock lock(mutex);
        return sensors;
    }

    Return<void> getCurrentTemperatures(bool filter, TemperatureType type,
                                        getCurrentTemperatures_cb cb) override {
        std::vector<Temperature> result;
        auto current = snapshot();
        for (const auto& s : current.list) {
            auto t = reading(s);
            if (!filter || t.type == type) result.push_back(t);
        }
        cb(ok, result);
        return Void();
    }

    Return<void> getTemperatureThresholds(bool filter, TemperatureType type,
                                         getTemperatureThresholds_cb cb) override {
        std::vector<TemperatureThreshold> result;
        auto current = snapshot();
        for (const auto& s : current.list) {
            TemperatureThreshold t{};
            t.type = static_cast<TemperatureType>(s.kind);
            if (filter && t.type != type) continue;
            t.name = s.name;
            t.vrThrottlingThreshold = NAN;
            for (int i = 0; i <= talkman::SHUTDOWN; ++i) {
                t.coldThrottlingThresholds[i] = NAN;
                t.hotThrottlingThresholds[i] = NAN;
            }
            t.hotThrottlingThresholds[talkman::SHUTDOWN] = s.limit;
            if (t.name == "msm_therm") {
                for (int i = talkman::LIGHT; i <= talkman::SEVERE; ++i)
                    t.hotThrottlingThresholds[i] = talkman::trips[i];
            }
            result.push_back(t);
        }
        cb(ok, result);
        return Void();
    }

    Return<void> registerThermalChangedCallback(const Callback& callback, bool filter,
            TemperatureType type, registerThermalChangedCallback_cb cb) override {
        bool added = false;
        {
            Lock lock(mutex);
            if (callback && find(callback) == listeners.end()) {
                listeners.push_back({callback, filter, type});
                added = true;
            }
        }
        cb(added ? ok : failure("Null or duplicate callback"));
        return Void();
    }

    Return<void> unregisterThermalChangedCallback(const Callback& callback,
            unregisterThermalChangedCallback_cb cb) override {
        bool removed = false;
        {
            Lock lock(mutex);
            auto it = find(callback);
            if (it != listeners.end()) {
                listeners.erase(it);
                removed = true;
            }
        }
        cb(removed ? ok : failure("Unknown callback"));
        return Void();
    }

    Return<void> getTemperatures(getTemperatures_cb cb) override {
        std::vector<v1::Temperature> result;
        auto current = snapshot();
        for (const auto& s : current.list) {
            float trip = std::string_view(s.zone) == "msm_therm" ? talkman::trips[1] : NAN;
            result.push_back({static_cast<v1::TemperatureType>(s.kind), s.name,
                              s.value, trip, s.limit, NAN});
        }
        cb(ok, result);
        return Void();
    }

    Return<void> getCpuUsages(getCpuUsages_cb cb) override {
        cb(failure("CPU accounting unavailable"), {});
        return Void();
    }

    Return<void> getCoolingDevices(getCoolingDevices_cb cb) override {
        cb(ok, {});
        return Void();
    }

    Return<void> getCurrentCoolingDevices(bool, CoolingType, getCurrentCoolingDevices_cb cb) override {
        cb(ok, {});
        return Void();
    }

public:
    Thermal() { sensors.poll("/sys/class/thermal"); }

    void monitor() {
        for (;;) {
            // Relative sleep, no wakeup alarm or wakelock. Binder reads never
            // count as additional shutdown samples.
            std::this_thread::sleep_for(std::chrono::seconds(5));
            auto next = snapshot();
            next.poll("/sys/class/thermal");
            std::vector<Temperature> events;
            std::vector<Listener> targets;
            {
                Lock lock(mutex);
                for (size_t i = 0; i < std::size(next.list); ++i) {
                    if (next.list[i].level != sensors.list[i].level)
                        events.push_back(reading(next.list[i]));
                }
                sensors = next;
                if (!events.empty()) targets = listeners;
            }
            for (const auto& l : targets) {
                for (const auto& t : events) {
                    if (l.filter && l.type != t.type) continue;
                    if (!l.callback->notifyThrottling(t).isOk()) {
                        Lock lock(mutex);
                        auto it = find(l.callback);
                        if (it != listeners.end()) listeners.erase(it);
                        break;
                    }
                }
            }
        }
    }
};
}  // namespace

int main() {
    android::hardware::configureRpcThreadpool(2, true);
    android::sp<Thermal> service = new Thermal();
    if (service->registerAsService() != android::OK) return 1;
    std::thread([service] { service->monitor(); }).detach();
    android::hardware::joinRpcThreadpool();
    return 0;
}
