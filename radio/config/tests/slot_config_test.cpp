// SPDX-License-Identifier: Apache-2.0
// Host check: c++ -std=c++14 -fsyntax-only radio/config/tests/slot_config_test.cpp
#include "../SlotConfig.h"
#include <array>

using talkman::hasLiveModemCount;
using talkman::isAdvertisedModem;

// All 256 possible HIDL uint8_t inputs, for both supported configurations.
constexpr bool checkSlots(uint32_t slots) {
    for (unsigned i = 0; i != 256; ++i) {
        bool advertised = i == 0 || (slots == 2 && i == 1);
        bool unchanged = (slots == 1 && i == 1) || (slots == 2 && i == 2);
        if (isAdvertisedModem(slots, i) != advertised ||
            hasLiveModemCount(slots, i) != unchanged) return false;
    }
    return true;
}
static_assert(checkSlots(1), "single-SIM contract");
static_assert(checkSlots(2), "dual-SIM contract");

using talkman::hasFixedSlotMapping;
constexpr std::array<uint32_t, 0> noSlots{};
constexpr std::array<uint32_t, 1> oneSlot{{0}}, wrongSingle{{1}};
constexpr std::array<uint32_t, 2> twoSlots{{0, 1}}, swapped{{1, 0}},
        duplicate{{0, 0}}, outOfRange{{0, 2}};
static_assert(hasFixedSlotMapping(1, oneSlot) && hasFixedSlotMapping(2, twoSlots),
              "existing mapping must succeed");
static_assert(!hasFixedSlotMapping(1, noSlots) && !hasFixedSlotMapping(2, noSlots) &&
              !hasFixedSlotMapping(1, twoSlots) && !hasFixedSlotMapping(2, oneSlot),
              "require one mapping entry for every live slot");
static_assert(!hasFixedSlotMapping(1, wrongSingle) && !hasFixedSlotMapping(2, outOfRange) &&
              !hasFixedSlotMapping(2, duplicate) && !hasFixedSlotMapping(2, swapped),
              "unaddressable, duplicate or unsupported mappings must not report success");
