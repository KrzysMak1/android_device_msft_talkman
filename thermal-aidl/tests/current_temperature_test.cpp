// SPDX-License-Identifier: Apache-2.0
#include "../CurrentTemperature.h"

using aidl::android::hardware::thermal::impl::cityman::reportedTemperature;

// Valid current observations and the existing status-notification path are
// numerically unchanged; the unavailable direct query is not a stale value.
static_assert(reportedTemperature(37.25f, true, true) == 37.25f);
static_assert(reportedTemperature(-12.0f, true, true) == -12.0f);
static_assert(reportedTemperature(0.0f, true, true) == 0.0f);
static_assert(reportedTemperature(37.25f, true, false) == 37.25f);
static_assert(reportedTemperature(37.25f, false, false) == 37.25f);
constexpr float unavailable = reportedTemperature(37.25f, false, true);
static_assert(unavailable != unavailable);
