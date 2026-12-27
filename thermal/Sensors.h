#pragma once

#include <cmath>
#include <string>

namespace talkman {

// NOT 1:1 with Windows. Numeric values match the HIDL 2.0 enums.
enum Kind { CPU, GPU, BATTERY, SKIN };
enum Level { NONE, LIGHT, MODERATE, SEVERE, SHUTDOWN = 6 };

struct Sensor {
    Kind kind;
    const char* name;
    const char* zone;
    float limit = NAN;
    float value = NAN;
    int level = NONE;
    int consecutive = 0;

    void update(float celsius, bool boardHot);
};

struct Sensors {
    // Keep order stable even if a zone goes offline. CPU0/1 share one TSENS.
    Sensor list[10] = {
        {CPU, "CPU0", "tsens_tz_sensor7", 115},
        {CPU, "CPU1", "tsens_tz_sensor7", 115},
        {CPU, "CPU2", "tsens_tz_sensor9", 115},
        {CPU, "CPU3", "tsens_tz_sensor10", 115},
        {CPU, "CPU4", "tsens_tz_sensor13", 115},
        {CPU, "CPU5", "tsens_tz_sensor14", 115},
        {GPU, "GPU", "tsens_tz_sensor12"},
        {BATTERY, "battery", "battery", 60},
        {SKIN, "skin", "quiet_therm"},
        {SKIN, "msm_therm", "msm_therm"},
    };

    void poll(const std::string& root);
};

// Only msm_therm drives the thermal-engine cluster/GPU steps.
constexpr int trips[] = {0, 48, 52, 56};
constexpr int clears[] = {0, 45, 49, 53};

}  // namespace talkman
