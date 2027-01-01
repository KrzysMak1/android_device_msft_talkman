// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <limits>

namespace aidl::android::hardware::thermal::impl::cityman {

// Temperature.aidl requires NaN if a current reading is unavailable. Only
// direct current queries use this marker; preserve the cached value supplied
// to the existing status-change callback path and diagnostic state.
constexpr float reportedTemperature(float lastGood, bool sampleAvailable, bool currentQuery) {
    return currentQuery && !sampleAvailable ? std::numeric_limits<float>::quiet_NaN()
                                             : lastGood;
}

}  // namespace aidl::android::hardware::thermal::impl::cityman
