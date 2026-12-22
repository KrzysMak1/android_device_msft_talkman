// SPDX-License-Identifier: Apache-2.0
#include "NmeaSentence.h"

#ifndef TALKMAN_NMEA_STANDALONE
#include <gtest/gtest.h>
#endif

#include <stdio.h>
#include <string>
#include <vector>

using talkman_gnss::copyNmea;

static int runCases() {
    int failures = 0;
    auto expect = [&](const char* name, const std::string& got, const std::string& want) {
        if (got != want) {
            fprintf(stderr, "FAIL %s (got %zu bytes, expected %zu)\n", name, got.size(), want.size());
            ++failures;
        }
    };
    // This is the pinned AP formatter's no-fix RMC, NOT a valid fix.
    const std::string complete = "$GPRMC,,V,,,,,,,,,,N*53\r\n";
    const std::vector<char> modem(complete.begin(), complete.end()); // No NUL.
    expect("complete counted modem record", copyNmea(modem.data(), modem.size()), complete);
    // Exact callback span: the checksum formatter omitted '$' in its returned count.
    const std::vector<char> ap(complete.begin(), complete.end() - 1);
    expect("CAF AP count ending with CR", copyNmea(ap.data(), ap.size()), complete);
    expect("do not read uncounted suffix", copyNmea("abcXYZ", 3), "abc");
    expect("terminator included", copyNmea(complete.c_str(), complete.size() + 1), complete);
    const char embedded[] = {'a', 'b', '\0', 'z'};
    expect("ignore bytes after first NUL", copyNmea(embedded, sizeof(embedded)), "ab");
    expect("empty", copyNmea("", 1), "");
    expect("null", copyNmea(nullptr, 42), "");
    expect("zero length", copyNmea("x", 0), "");
    expect("negative length", copyNmea("x", -1), "");
    const std::string broken = "$GPRMC,,V,,,,,,,,,,N*00\r";
    expect("do not repair invalid checksum", copyNmea(broken.data(), broken.size()), broken);
    expect("do not infer arbitrary suffix", copyNmea("abc\r", 4), "abc\r");
    const std::string two = complete + complete;
    expect("unchanged complete batch", copyNmea(two.data(), two.size()), two);
    const std::string longer = std::string(6, '$') + std::string(290, 'p') + "\r\n";
    expect("no artificial 19.1 cap", copyNmea(longer.data(), longer.size()), longer);
    return failures;
}

#ifdef TALKMAN_NMEA_STANDALONE
int main() {
    return runCases() != 0;
}
#else
TEST(TalkmanGnssNmea, LegacyCallbackSpans) {
    EXPECT_EQ(0, runCases());
}
#endif
