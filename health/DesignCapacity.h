// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <cstdint>

namespace talkman {
// Read-only fallback for the Health 2.1 design capacity field (0 = unknown).
int32_t designCapacityUah(bool batteryPresent, int32_t reportedUah, const char* bmsPath);
}  // namespace talkman
