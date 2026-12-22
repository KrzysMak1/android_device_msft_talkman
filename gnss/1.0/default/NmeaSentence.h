// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>
#include <string.h>

namespace talkman_gnss {

// CAF's modem path supplies exactly count bytes; an optional NUL belongs
// to the span only if counted. Never dereference data[count].
inline std::string copyNmea(const char* data, int count) {
    if (data == nullptr || count <= 0) return {};
    const size_t limit = static_cast<size_t>(count);
    const size_t n = strnlen(data, limit);
    std::string sentence(data, n);

    // The pinned msm8994 AP formatter skips '$' when counting, so its
    // checked sentence ends in "*HH\r" inside the span. Restore framing
    // ONLY for that form, without reading the next byte or changing data.
    if (n != limit || n < 6 || sentence.front() != '$' || sentence.back() != '\r') {
        return sentence;
    }
    const size_t star = n - 4;
    if (sentence[star] != '*' || sentence.find_first_of("$*\r\n", 1) != star) {
        return sentence;
    }
    unsigned char checksum = 0;
    for (size_t i = 1; i < star; ++i) checksum ^= static_cast<unsigned char>(sentence[i]);
    constexpr char hex[] = "0123456789ABCDEF";
    if (sentence[star + 1] == hex[checksum >> 4] && sentence[star + 2] == hex[checksum & 15]) {
        sentence.push_back('\n');
    }
    return sentence;
}

}  // namespace talkman_gnss
