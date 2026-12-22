// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cstddef>

namespace talkman_gnss {

// Same callback signature as GpsDebugInterface::get_internal_state.
// Reserve a byte for our own terminator; the provider need not write one.
template <std::size_t N>
bool readLegacyDebugText(std::size_t (*read)(char*, std::size_t), char (&buffer)[N]) {
    static_assert(N > 1, "debug text needs payload space and a terminator");
    std::fill_n(buffer, N, '\0');
    if (!read) return false;
    constexpr std::size_t capacity = N - 1;
    const std::size_t count = read(buffer, capacity);
    buffer[std::min(count, capacity)] = '\0';
    return true;
}

}  // namespace talkman_gnss
