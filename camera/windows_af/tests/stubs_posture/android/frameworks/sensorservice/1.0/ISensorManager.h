#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

namespace android {

class RefBase {
public:
    virtual ~RefBase() = default;
    void incStrong() const { refs_.fetch_add(1, std::memory_order_relaxed); }
    void decStrong() const {
        if (refs_.fetch_sub(1, std::memory_order_acq_rel) == 1)
            delete this;
    }
private:
    mutable std::atomic<int> refs_{0};
};

template <typename T>
class sp {
public:
    sp() = default;
    sp(std::nullptr_t) {}
    sp(T* p) : ptr_(p) {
        if (ptr_) ptr_->incStrong();
    }
    sp(const sp& o) : ptr_(o.ptr_) {
        if (ptr_) ptr_->incStrong();
    }
    sp(sp&& o) noexcept : ptr_(o.ptr_) { o.ptr_ = nullptr; }
    template <typename U>
    sp(const sp<U>& o) : ptr_(o.get()) {
        if (ptr_) ptr_->incStrong();
    }
    ~sp() { clear(); }

    sp& operator=(const sp& o) {
        if (this != &o) {
            if (o.ptr_) o.ptr_->incStrong();
            if (ptr_) ptr_->decStrong();
            ptr_ = o.ptr_;
        }
        return *this;
    }
    sp& operator=(sp&& o) noexcept {
        if (this != &o) {
            if (ptr_) ptr_->decStrong();
            ptr_ = o.ptr_;
            o.ptr_ = nullptr;
        }
        return *this;
    }
    sp& operator=(T* p) {
        if (ptr_ != p) {
            if (p) p->incStrong();
            if (ptr_) ptr_->decStrong();
            ptr_ = p;
        }
        return *this;
    }

    void clear() {
        if (ptr_) {
            ptr_->decStrong();
            ptr_ = nullptr;
        }
    }
    T* get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }
    bool operator!() const { return ptr_ == nullptr; }

private:
    T* ptr_ = nullptr;
};

template <typename T>
class wp {
public:
    wp() = default;
    wp(T* p) : ptr_(p) {}
    wp(const sp<T>& p) : ptr_(p.get()) {}
private:
    T* ptr_ = nullptr;
};

namespace hidl {
namespace base {
namespace V1_0 {
struct IBase : public virtual RefBase {
    ~IBase() override = default;
};
}  // namespace V1_0
}  // namespace base
}  // namespace hidl

namespace hardware {

struct hidl_death_recipient : public virtual RefBase {
    virtual void serviceDied(uint64_t cookie,
                             const wp<hidl::base::V1_0::IBase>& who) = 0;
};

template <typename T>
class Return {
public:
    Return(T val, bool ok = true) : val_(val), ok_(ok) {}
    bool isOk() const { return ok_; }
    operator T() const { return val_; }
private:
    T val_;
    bool ok_;
};

template <>
class Return<void> {
public:
    Return(bool ok = true) : ok_(ok) {}
    bool isOk() const { return ok_; }
private:
    bool ok_;
};

inline Return<void> Void() { return Return<void>(true); }

namespace sensors {
namespace V1_0 {

enum class SensorType : int32_t {
    ACCELEROMETER = 1,
};

struct SensorInfo {
    int32_t sensorHandle = 0;
};

struct Vec3 {
    float x = 0;
    float y = 0;
    float z = 0;
};

struct Event {
    int64_t timestamp = 0;
    int32_t sensorHandle = 0;
    SensorType sensorType = SensorType::ACCELEROMETER;
    struct {
        Vec3 vec3;
    } u;
};

}  // namespace V1_0
}  // namespace sensors
}  // namespace hardware

namespace frameworks {
namespace sensorservice {
namespace V1_0 {

enum class Result : int32_t {
    OK = 0,
    UNKNOWN_ERROR = -1,
};

struct IEventQueueCallback : public virtual hidl::base::V1_0::IBase {
    virtual hardware::Return<void> onEvent(const hardware::sensors::V1_0::Event& event) = 0;
};

struct IEventQueue : public virtual hidl::base::V1_0::IBase {
    virtual hardware::Return<Result> enableSensor(int32_t sensorHandle,
                                                  int32_t samplingPeriodUs,
                                                  int64_t maxBatchReportLatencyUs) = 0;
    virtual hardware::Return<Result> disableSensor(int32_t sensorHandle) = 0;
    virtual hardware::Return<bool> linkToDeath(const sp<hardware::hidl_death_recipient>& recipient,
                                               uint64_t cookie) = 0;
    virtual hardware::Return<bool> unlinkToDeath(
        const sp<hardware::hidl_death_recipient>& recipient) = 0;
};

struct ISensorManager : public virtual hidl::base::V1_0::IBase {
    using getDefaultSensor_cb =
        std::function<void(const hardware::sensors::V1_0::SensorInfo&, Result)>;
    using createEventQueue_cb = std::function<void(const sp<IEventQueue>&, Result)>;

    virtual hardware::Return<void> getDefaultSensor(hardware::sensors::V1_0::SensorType type,
                                                    getDefaultSensor_cb cb) = 0;
    virtual hardware::Return<void> createEventQueue(const sp<IEventQueueCallback>& callback,
                                                    createEventQueue_cb cb) = 0;

    static sp<ISensorManager> tryGetService();
};

}  // namespace V1_0
}  // namespace sensorservice
}  // namespace frameworks
}  // namespace android
