// SPDX-License-Identifier: Apache-2.0
#include "DesignCapacity.h"

#include <fstream>
#include <string>

namespace talkman {

int32_t designCapacityUah(bool batteryPresent, int32_t reportedUah, const char* bmsPath) {
    if (!batteryPresent) return 0;
    // Keep an existing reading that meets the Health 2.1 interface contract.
    if (reportedUah > 100'000 && reportedUah < 100'000'000) return reportedUah;

    // qpnp-fg exports the capacity of the loaded BV-T5E profile in microamp
    // hours. The 19.1 Talkman port accepts the 3000 mAh pack ±20%. Never
    // return this reference in place of a missing or invalid reading.
    constexpr int32_t kNominalUah = 3'000'000;
    std::ifstream input(bmsPath);
    int64_t value;
    std::string extra;
    if (!(input >> value) || (input >> extra) || input.bad() ||
        value < kNominalUah * 8 / 10 || value > kNominalUah * 12 / 10) {
        return 0;
    }
    return static_cast<int32_t>(value);
}

}  // namespace talkman
