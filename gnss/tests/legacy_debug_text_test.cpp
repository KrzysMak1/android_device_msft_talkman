// SPDX-License-Identifier: Apache-2.0
// Host: c++ -std=c++17 -Wall -Wextra -Werror gnss/tests/legacy_debug_text_test.cpp -o /tmp/debug-text-test
#include "../1.0/default/LegacyDebugText.h"

#include <cassert>
#include <cstring>

#ifdef NDEBUG
#error Run this test with assertions enabled.
#endif

int main() {
    using talkman_gnss::readLegacyDebugText;
    char buffer[6];
    assert(!readLegacyDebugText(nullptr, buffer));
    assert(buffer[0] == '\0');

    assert(readLegacyDebugText([](char* dst, std::size_t n) -> std::size_t {
        assert(n == 5);  // Same capacity as before; terminator is separate.
        std::memcpy(dst, "OK   ", n);
        return 2;
    }, buffer));
    assert(std::strcmp(buffer, "OK") == 0);

    assert(readLegacyDebugText([](char* dst, std::size_t n) -> std::size_t {
        std::memcpy(dst, "READY", n);
        return n;
    }, buffer));
    assert(std::strcmp(buffer, "READY") == 0);

    assert(readLegacyDebugText([](char*, std::size_t) -> std::size_t { return 0; }, buffer));
    assert(buffer[0] == '\0');
}
