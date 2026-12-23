// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string.h>

#include <string>

namespace talkman_gnss {

// Copies an NMEA callback span of the msm8994 GPS HAL. Nothing past `length`
// is read: the modem path (libloc_api_v02 passes strlen(), LocEngReportNmea
// copies exactly that many bytes) has no terminator. The AP formatter
// (loc_eng_nmea_put_checksum) returns one byte less than the sentence, which
// drops the "\n" of the final "\r\n"; it is put back.
inline std::string copyNmea(const char* nmea, int length) {
    static constexpr int kMaxNmea = 255;  // CAF NMEA_SENTENCE_MAX_LENGTH is 200
    if (nmea == nullptr || length <= 0) return std::string();
    const size_t limit = static_cast<size_t>(length < kMaxNmea ? length : kMaxNmea);
    std::string sentence(nmea, strnlen(nmea, limit));
    if (!sentence.empty() && sentence.back() == '\r') sentence += '\n';
    return sentence;
}

}  // namespace talkman_gnss
