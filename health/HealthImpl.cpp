/*
 * Copyright (C) 2019 The Android Open Source Project
 * SPDX-License-Identifier: Apache-2.0
 */
// Based on hardware/interfaces/health/2.1/default/impl.cpp.
#include "DesignCapacity.h"

#include <health/utils.h>
#include <health2impl/Health.h>
#include <memory>
#include <string_view>
#include <utility>

namespace {
using ::android::hardware::health::V2_1::HealthInfo;
using ::android::hardware::health::V2_1::implementation::Health;

class TalkmanHealth final : public Health {
  public:
    using Health::Health;

  protected:
    void UpdateHealthInfo(HealthInfo* info) override {
        Health::UpdateHealthInfo(info);
        info->batteryFullChargeDesignCapacityUah = talkman::designCapacityUah(
            info->legacy.legacy.batteryPresent, info->batteryFullChargeDesignCapacityUah,
            "/sys/class/power_supply/bms/charge_full_design");
    }
};
}  // namespace

extern "C" ::android::hardware::health::V2_1::IHealth* HIDL_FETCH_IHealth(const char* instance) {
    if (!instance || std::string_view(instance) != "default") return nullptr;
    auto config = std::make_unique<healthd_config>();
    ::android::hardware::health::InitHealthdConfig(config.get());
    return new TalkmanHealth(std::move(config));
}
