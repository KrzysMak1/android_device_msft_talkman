/* Just enough of the generated HIDL header to build Power.cpp on a PC. */
#pragma once
#include <hidl/Status.h>
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace android {
namespace hardware {
template <typename T>
using hidl_vec = std::vector<T>;
namespace power {
namespace V1_0 {

enum class PowerHint : uint32_t {
    VSYNC = 1,
    INTERACTION = 2,
    VIDEO_ENCODE = 3,
    VIDEO_DECODE = 4,
    LOW_POWER = 5,
    SUSTAINED_PERFORMANCE = 6,
    VR_MODE = 7,
    LAUNCH = 8,
};
enum class Feature : uint32_t { POWER_FEATURE_DOUBLE_TAP_TO_WAKE = 1 };
enum class Status : uint32_t { SUCCESS = 0, FILESYSTEM_ERROR = 1 };

struct PowerStatePlatformSleepState {
    std::string name;
    uint64_t residencyInMsecSinceBoot = 0;
    uint64_t totalTransitions = 0;
    bool supportedOnlyInSuspend = false;
};

struct IPower {
    using getPlatformLowPowerStats_cb =
            std::function<void(const hidl_vec<PowerStatePlatformSleepState> &, Status)>;
    virtual ~IPower() = default;
    virtual Return<void> setInteractive(bool interactive) = 0;
    virtual Return<void> powerHint(PowerHint hint, int32_t data) = 0;
    virtual Return<void> setFeature(Feature feature, bool activate) = 0;
    virtual Return<void> getPlatformLowPowerStats(getPlatformLowPowerStats_cb cb) = 0;
};

}  // namespace V1_0
}  // namespace power
}  // namespace hardware
}  // namespace android
