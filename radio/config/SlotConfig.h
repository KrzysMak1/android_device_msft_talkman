// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>

namespace talkman {

// getPhoneCapability advertises exactly the zero-based IDs [0, slots).
constexpr bool isAdvertisedModem(uint32_t slots, uint8_t id) {
    return id < slots;
}

// getModemsConfig reports a fixed count; resizing is not implemented.
constexpr bool hasLiveModemCount(uint32_t slots, uint8_t requested) {
    return requested == slots;
}

// Physical slot i is always reported as logical slot i by getSimSlotsStatus.
template <typename SlotMap>
constexpr bool hasFixedSlotMapping(uint32_t slots, const SlotMap& map) {
    if (map.size() != slots) return false;
    for (uint32_t i = 0; i < slots; ++i) {
        if (map[i] != i) return false;
    }
    return true;
}

}  // namespace talkman
