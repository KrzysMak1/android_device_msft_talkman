// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string.h>

#include <string>

namespace talkman_gnss {

// Copies an NMEA callback span of the msm8994 GPS HAL. Nothing past `length`
// is read: the modem path (libloc_api_v02 passes strlen(), LocEngReportNmea
// copies exactly that many bytes) has no terminator. The AP formatter
// (loc_eng_nmea_put_checksum) returns one byte less than the sentence, which
// drops the "\n" of the final "\r\n"; restore it only for a complete,
// checksum-valid AP record inside the existing size bound.
inline std::string copyNmea(const char* nmea, int length) {
    static constexpr int kMaxNmea = 255;  // CAF NMEA_SENTENCE_MAX_LENGTH is 200
    if (nmea == nullptr || length <= 0) return std::string();
    const size_t limit = static_cast<size_t>(length < kMaxNmea ? length : kMaxNmea);
    const size_t n = strnlen(nmea, limit);
    std::string sentence(nmea, n);

    // The pinned msm8994 AP formatter skips '$' when counting, so its
    // checked sentence ends in "*HH\r" inside the span. Restore framing
    // ONLY for that form, without reading the next byte or changing data.
    if (length > kMaxNmea || n != limit || n < 6 || sentence.front() != '$' || sentence.back() != '\r') {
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
