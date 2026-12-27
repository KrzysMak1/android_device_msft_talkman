#pragma once

#include <string>

namespace talkman {

// Zones where Windows powers off (_CRT) well below thermal-engine's own 115 C.
// thermal-engine would act on one sample, so this separate check wants the
// temperature confirmed. NOT 1:1 with Windows: the confirmation, the intervals
// and the plausibility window. All three zones report whole degrees.
struct Critical {
    const char* zone;
    int celsius;
    int plausible;  // above: a broken sensor
    int maxStep;    // between two samples; 0 = any (a die heats within a second)
    int hotSeconds; // interval close to the limit
};

constexpr Critical kCritical[] = {
    {"msm_therm", 56, 100, 8, 2},          // TZ61, QCOM248C, board
    {"emmc_therm", 68, 100, 8, 2},         // TZ51, QCOM248D, board at the eMMC
    {"tsens_tz_sensor9", 90, 150, 0, 1},   // TZ89, QCOM2479, cpu2
};

class BoardGuard {
  public:
    static constexpr int kSamples = 4;

    explicit BoardGuard(const Critical& limit) : limit_(limit) {}
    // One sample; ok = false for a failed read. True: power off now.
    bool sample(bool ok, int celsius);
    // Seconds until the next sample.
    int interval() const {
        return hot_ || last_ >= limit_.celsius - 6 ? limit_.hotSeconds : 5;
    }

  private:
    const Critical limit_;
    int last_ = 0;
    int hot_ = 0;
};

// Path of the zone's temp file, empty if there is none.
std::string findZone(const std::string& root, const std::string& type);
bool readCelsius(const std::string& path, int* celsius);

}  // namespace talkman
