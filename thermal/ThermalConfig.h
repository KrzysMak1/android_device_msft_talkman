#pragma once

#include <string>

namespace talkman {

// NOT 1:1 with Windows. Validates an opt-in thermal-engine configuration
// against the Talkman baseline config so thermal-engine never runs without a
// valid config and never loosens any existing protection.
struct ThermalConfigResult {
    bool ok = false;
    std::string error;
};

// Validates that candidatePath is a regular, readable, well-formed
// thermal-engine config that never loosens any limit in baselinePath.
ThermalConfigResult validateThermalConfigFile(const std::string& baselinePath,
                                              const std::string& candidatePath);

// Selects winPath only when propValue == "1" and validateThermalConfigFile()
// succeeds; otherwise returns defaultPath (never empty).
std::string selectThermalConfig(const std::string& propValue,
                                const std::string& defaultPath,
                                const std::string& winPath,
                                std::string* reason = nullptr);

}  // namespace talkman
