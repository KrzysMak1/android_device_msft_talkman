#include "Sensors.h"

#include <charconv>
#include <fstream>
#include <iterator>
#include <string_view>
#include <type_traits>

namespace talkman {

// NOT 1:1 with Windows. Sysfs emits one decimal integer, optionally newline terminated.
static std::string readLine(const std::string& path) {
    std::ifstream file(path);
    std::string line;
    if (!std::getline(file, line) || file.peek() != EOF || file.bad()) return {};
    return line;
}

static float temperature(const std::string& path, Kind kind) {
    auto line = readLine(path);
    int raw;
    const char* end = line.data() + line.size();
    auto result = std::from_chars(line.data(), end, raw);
    if (result.ec != std::errc() || result.ptr != end) return NAN;

    // Measured on RM-1104 and listed in /sys/module/msm_thermal/sensor_info:
    // TSENS and the ADC thermistors give degrees, only the battery gives
    // thousandths. Reject implausible readings before comparing with a trip.
    if (kind == BATTERY) return raw >= -40000 && raw <= 100000 ? raw / 1000.0f : NAN;
    // An open thermistor (quiet_therm on RM-1104) is clamped to exactly -40.
    if (kind == SKIN) return raw > -40 && raw <= 100 ? raw : NAN;
    return raw >= -40 && raw <= 150 ? raw : NAN;
}

void Sensor::update(float celsius, bool boardHot) {
    float previous = value;
    value = celsius;
    if (!std::isfinite(value)) {
        consecutive = 0;
        level = NONE;
    } else if (std::string_view(zone) == "msm_therm") {
        while (level < SEVERE && value >= trips[level + 1]) ++level;
        while (level > NONE && value <= clears[level]) --level;
    } else if (boardHot && value >= limit) {
        // Only battery and CPUs have a finite limit. Require three live
        // samples. A constant high reading cannot arm a framework shutdown.
        if (value == previous) consecutive = 1;
        else if (consecutive < 3) ++consecutive;
        if (consecutive == 3) level = SHUTDOWN;
    } else {
        consecutive = 0;
        level = NONE;
    }
}

void Sensors::poll(const std::string& root) {
    float values[std::extent_v<decltype(list)>];
    bool boardHot = false;
    for (auto& v : values) v = NAN;
    for (int i = 0; i < 48; ++i) {
        auto path = root + "/thermal_zone" + std::to_string(i);
        auto type = readLine(path + "/type");
        if (type.empty()) continue;
        for (size_t j = 0; j < std::size(list); ++j) {
            if (type != list[j].zone) continue;
            values[j] = temperature(path + "/temp", list[j].kind);
            // Independent evidence for Android only. A single faulty zone
            // must not shut down the phone. thermal-engine remains autonomous.
            if (type == "msm_therm") boardHot = values[j] >= trips[LIGHT];
            if (j == 0) values[1] = values[0];
            break;
        }
    }
    for (size_t j = 0; j < std::size(list); ++j) list[j].update(values[j], boardHot);
}

}  // namespace talkman
