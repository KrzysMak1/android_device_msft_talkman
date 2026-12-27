#include "BoardGuard.h"

#include <cstdlib>
#include <fstream>

namespace talkman {

bool BoardGuard::sample(bool ok, int celsius) {
    if (!ok || celsius < -30 || celsius > limit_.plausible) {
        hot_ = 0;
        last_ = 0;
        return false;
    }
    // A circuit board does not heat this fast: start counting again from a
    // reading that agrees with the one before it.
    const bool jump = limit_.maxStep && std::abs(celsius - last_) > limit_.maxStep;
    last_ = celsius;
    if (celsius < limit_.celsius || jump) {
        hot_ = 0;
        return false;
    }
    return ++hot_ >= kSamples;
}

std::string findZone(const std::string& root, const std::string& type) {
    for (int i = 0; i < 64; ++i) {
        const std::string zone = root + "/thermal_zone" + std::to_string(i);
        std::ifstream f(zone + "/type");
        std::string name;
        if (f >> name && name == type) return zone + "/temp";
    }
    return {};
}

bool readCelsius(const std::string& path, int* celsius) {
    std::ifstream f(path);
    return static_cast<bool>(f >> *celsius);
}

}  // namespace talkman
