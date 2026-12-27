#include "ThermalConfig.h"

#include <charconv>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <set>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace talkman {
namespace {

constexpr size_t kMaxConfigBytes = 65536;
constexpr int kMinTempMilliC = -40000;
constexpr int kMaxTempMilliC = 150000;
constexpr int kMaxSamplingMs = 60000;

struct MonitorRule {
    std::string sensor;
    std::string action;
    int threshold = 0;
    int clear = 0;
    int info = 0;
    int sampling = 0;
    bool descending = false;
};

struct ParsedConfig {
    int globalSampling = 0;
    bool hasPolledSensor = false;
    std::vector<MonitorRule> rules;
};

std::string trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) ++start;
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) --end;
    return std::string(sv.substr(start, end - start));
}

std::vector<std::string> splitWhitespace(std::string_view sv) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        size_t start = i;
        while (i < sv.size() && !std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        if (i > start) out.emplace_back(sv.substr(start, i - start));
    }
    return out;
}

std::vector<std::string> splitChar(std::string_view sv, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t pos = sv.find(sep, start);
        if (pos == std::string_view::npos) {
            out.emplace_back(sv.substr(start));
            break;
        }
        out.emplace_back(sv.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

bool parseInt(std::string_view sv, int& out) {
    if (sv.empty()) return false;
    const char* begin = sv.data();
    const char* end = begin + sv.size();
    auto res = std::from_chars(begin, end, out);
    return res.ec == std::errc() && res.ptr == end;
}

bool readRegularFile(const std::string& path, std::string& content, std::string& err) {
    int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        err = "cannot open " + path + ": " + std::strerror(errno);
        return false;
    }
    struct stat st {};
    if (fstat(fd, &st) != 0) {
        err = "cannot stat " + path + ": " + std::strerror(errno);
        close(fd);
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        err = path + " is not a regular file";
        close(fd);
        return false;
    }
    if (st.st_size <= 0) {
        err = path + " is empty";
        close(fd);
        return false;
    }
    if (static_cast<size_t>(st.st_size) > kMaxConfigBytes) {
        err = path + " exceeds maximum config size";
        close(fd);
        return false;
    }
    content.clear();
    content.reserve(static_cast<size_t>(st.st_size));
    char buf[4096];
    while (true) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            err = "read error on " + path + ": " + std::strerror(errno);
            close(fd);
            return false;
        }
        if (n == 0) break;
        if (content.size() + static_cast<size_t>(n) > kMaxConfigBytes) {
            err = path + " exceeds maximum config size";
            close(fd);
            return false;
        }
        if (std::memchr(buf, '\0', static_cast<size_t>(n)) != nullptr) {
            err = path + " contains NUL byte";
            close(fd);
            return false;
        }
        content.append(buf, static_cast<size_t>(n));
    }
    close(fd);
    if (content.empty()) {
        err = path + " is empty";
        return false;
    }
    return true;
}

// Canonical sensor map for MSM8992 Talkman (RM-1104).
// Rejects open thermistors (quiet_therm, pa_therm1) and absent sensors (xo_therm, xo_batt).
std::string canonicalSensor(const std::string& name) {
    static const std::map<std::string, std::string> kAllowed = {
        {"tsens_tz_sensor0", "tsens_tz_sensor0"},
        {"tsens_tz_sensor1", "tsens_tz_sensor1"},
        {"tsens_tz_sensor2", "pop_mem"},
        {"pop_mem", "pop_mem"},
        {"tsens_tz_sensor3", "tsens_tz_sensor3"},
        {"tsens_tz_sensor4", "tsens_tz_sensor4"},
        {"tsens_tz_sensor5", "tsens_tz_sensor5"},
        {"tsens_tz_sensor7", "cpu0-1"},
        {"cpu0-1", "cpu0-1"},
        {"tsens_tz_sensor9", "cpu2"},
        {"cpu2", "cpu2"},
        {"tsens_tz_sensor10", "cpu3"},
        {"cpu3", "cpu3"},
        {"tsens_tz_sensor11", "tsens_tz_sensor11"},
        {"tsens_tz_sensor12", "gpu"},
        {"gpu", "gpu"},
        {"tsens_tz_sensor13", "cpu4"},
        {"cpu4", "cpu4"},
        {"tsens_tz_sensor14", "cpu5"},
        {"cpu5", "cpu5"},
        {"pm8994_tz", "pm8994_tz"},
        {"msm_therm", "msm_therm"},
        {"emmc_therm", "emmc_therm"},
        {"pa_therm0", "pa_therm0"},
        {"battery", "battery"},
        {"bms", "bms"},
    };
    auto it = kAllowed.find(name);
    return it == kAllowed.end() ? std::string() : it->second;
}

bool isPolledSensor(const std::string& canonical) {
    return canonical == "msm_therm" || canonical == "emmc_therm" ||
           canonical == "pa_therm0" || canonical == "battery" || canonical == "bms";
}

enum class ActionDir { Invalid, LowerStricter, HigherStricter, InfoOnly };

ActionDir actionDirection(const std::string& action) {
    if (action == "shutdown" || action == "cluster0" || action == "cluster1" ||
        action == "cpu0" || action == "cpu1" || action == "cpu2" || action == "cpu3" ||
        action == "cpu4" || action == "cpu5" || action == "gpu" || action == "lcd") {
        return ActionDir::LowerStricter;
    }
    if (action == "battery" || action == "wireless" || action == "modem" ||
        action == "fusion" || action == "camera" || action == "camcorder" ||
        action == "wlan" || action == "mdp" || action == "venus" ||
        action == "vdd_restriction" || action == "vdd_dig_swmode" ||
        action == "hotplug_0" || action == "hotplug_1" || action == "hotplug_2" ||
        action == "hotplug_3" || action == "hotplug_4" || action == "hotplug_5") {
        return ActionDir::HigherStricter;
    }
    if (action == "report" || action == "none") {
        return ActionDir::InfoOnly;
    }
    return ActionDir::Invalid;
}

bool validSectionName(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (!std::isalnum(uc) && c != '_' && c != '-' && c != '.') return false;
    }
    return true;
}

bool validTempMilliC(int v) {
    if (v < kMinTempMilliC || v > kMaxTempMilliC) return false;
    // Catch whole-degree typos (e.g. 52 or 115 instead of 52000 or 115000).
    if (v > 0 && v < 1000) return false;
    return true;
}

bool finalizeSection(const std::string& name,
                     const std::map<std::string, std::string>& kv,
                     int globalSampling,
                     ParsedConfig& out,
                     std::string& err) {
    if (kv.empty()) {
        err = "empty section [" + name + "]";
        return false;
    }
    auto algoIt = kv.find("algo_type");
    if (algoIt == kv.end()) {
        err = "section [" + name + "] missing algo_type";
        return false;
    }
    const std::string& algo = algoIt->second;
    if (algo == "pid") {
        err = "section [" + name + "] uses unsupported algo_type pid on talkman";
        return false;
    }
    if (algo != "monitor" && algo != "ss") {
        err = "section [" + name + "] has unsupported algo_type '" + algo + "'";
        return false;
    }

    auto sensorIt = kv.find("sensor");
    if (sensorIt == kv.end()) {
        err = "section [" + name + "] missing sensor";
        return false;
    }
    std::string sensor = canonicalSensor(sensorIt->second);
    if (sensor.empty()) {
        err = "section [" + name + "] uses unsupported or open sensor '" + sensorIt->second + "'";
        return false;
    }

    int sampling = globalSampling;
    auto sampIt = kv.find("sampling");
    if (sampIt != kv.end()) {
        if (!parseInt(sampIt->second, sampling) || sampling <= 0 || sampling > kMaxSamplingMs) {
            err = "section [" + name + "] invalid sampling '" + sampIt->second + "'";
            return false;
        }
    }
    if (sampling <= 0 || sampling > kMaxSamplingMs) {
        err = "section [" + name + "] missing valid sampling";
        return false;
    }

    bool disabled = false;
    auto disIt = kv.find("disable");
    if (disIt != kv.end()) {
        int d = 0;
        if (disIt->second.empty()) {
            disabled = true;
        } else if (parseInt(disIt->second, d) && (d == 0 || d == 1)) {
            disabled = (d == 1);
        } else {
            err = "section [" + name + "] invalid disable value '" + disIt->second + "'";
            return false;
        }
    }

    if (algo == "ss") {
        static const std::set<std::string> kSsKeys = {
            "algo_type", "sensor", "sampling", "device", "set_point", "set_point_clr",
            "time_constant", "disable", "override"
        };
        for (const auto& [k, _] : kv) {
            if (kSsKeys.find(k) == kSsKeys.end()) {
                err = "section [" + name + "] unknown ss key '" + k + "'";
                return false;
            }
        }
        auto devIt = kv.find("device");
        auto spIt = kv.find("set_point");
        auto clrIt = kv.find("set_point_clr");
        if (devIt == kv.end() || spIt == kv.end() || clrIt == kv.end()) {
            err = "section [" + name + "] missing ss device/set_point/set_point_clr";
            return false;
        }
        if (actionDirection(devIt->second) == ActionDir::Invalid) {
            err = "section [" + name + "] invalid ss device '" + devIt->second + "'";
            return false;
        }
        int sp = 0, clr = 0;
        if (!parseInt(spIt->second, sp) || !parseInt(clrIt->second, clr) ||
            !validTempMilliC(sp) || !validTempMilliC(clr) || clr >= sp) {
            err = "section [" + name + "] invalid ss set_point/set_point_clr";
            return false;
        }
        if (!disabled && isPolledSensor(sensor)) out.hasPolledSensor = true;
        return true;
    }

    static const std::set<std::string> kMonitorKeys = {
        "algo_type", "sensor", "sampling", "thresholds", "thresholds_clr",
        "actions", "action_info", "descending", "disable", "override"
    };
    for (const auto& [k, _] : kv) {
        if (kMonitorKeys.find(k) == kMonitorKeys.end()) {
            err = "section [" + name + "] unknown monitor key '" + k + "'";
            return false;
        }
    }

    bool descending = false;
    auto descIt = kv.find("descending");
    if (descIt != kv.end()) {
        int d = 0;
        if (descIt->second.empty()) {
            descending = true;
        } else if (parseInt(descIt->second, d) && (d == 0 || d == 1)) {
            descending = (d == 1);
        } else {
            err = "section [" + name + "] invalid descending value";
            return false;
        }
    }

    auto tIt = kv.find("thresholds");
    auto cIt = kv.find("thresholds_clr");
    auto aIt = kv.find("actions");
    auto iIt = kv.find("action_info");
    if (tIt == kv.end() || cIt == kv.end() || aIt == kv.end() || iIt == kv.end()) {
        err = "section [" + name + "] missing thresholds/thresholds_clr/actions/action_info";
        return false;
    }

    auto tToks = splitWhitespace(tIt->second);
    auto cToks = splitWhitespace(cIt->second);
    auto aToks = splitWhitespace(aIt->second);
    auto iToks = splitWhitespace(iIt->second);
    if (tToks.empty() || tToks.size() != cToks.size() ||
        tToks.size() != aToks.size() || tToks.size() != iToks.size()) {
        err = "section [" + name + "] mismatched token counts";
        return false;
    }

    std::vector<int> ts(tToks.size()), cs(cToks.size());
    for (size_t idx = 0; idx < tToks.size(); ++idx) {
        if (!parseInt(tToks[idx], ts[idx]) || !parseInt(cToks[idx], cs[idx]) ||
            !validTempMilliC(ts[idx]) || !validTempMilliC(cs[idx])) {
            err = "section [" + name + "] invalid threshold value";
            return false;
        }
        if (!descending) {
            if (cs[idx] >= ts[idx]) {
                err = "section [" + name + "] thresholds_clr must be < thresholds";
                return false;
            }
            if (idx > 0 && (ts[idx] <= ts[idx - 1] || cs[idx] <= cs[idx - 1])) {
                err = "section [" + name + "] thresholds must be strictly increasing";
                return false;
            }
        } else {
            if (cs[idx] <= ts[idx]) {
                err = "section [" + name + "] descending thresholds_clr must be > thresholds";
                return false;
            }
            if (idx > 0 && (ts[idx] >= ts[idx - 1] || cs[idx] >= cs[idx - 1])) {
                err = "section [" + name + "] descending thresholds must be strictly decreasing";
                return false;
            }
        }

        auto subActions = splitChar(aToks[idx], '+');
        auto subInfos = splitChar(iToks[idx], '+');
        if (subActions.size() != subInfos.size()) {
            err = "section [" + name + "] mismatched '+' action/action_info count";
            return false;
        }
        for (size_t s = 0; s < subActions.size(); ++s) {
            if (actionDirection(subActions[s]) == ActionDir::Invalid) {
                err = "section [" + name + "] invalid action '" + subActions[s] + "'";
                return false;
            }
            int infoVal = 0;
            if (!parseInt(subInfos[s], infoVal) || infoVal < 0) {
                err = "section [" + name + "] invalid action_info '" + subInfos[s] + "'";
                return false;
            }
            if (!disabled) {
                out.rules.push_back(MonitorRule{
                    sensor, subActions[s], ts[idx], cs[idx], infoVal, sampling, descending
                });
            }
        }
    }

    if (!disabled && isPolledSensor(sensor)) out.hasPolledSensor = true;
    return true;
}

bool parseConfigText(const std::string& text, ParsedConfig& out, std::string& err) {
    out = ParsedConfig{};
    std::set<std::string> seenSections;
    std::string curSection;
    std::map<std::string, std::string> curKv;

    size_t pos = 0;
    int lineNo = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string_view rawLine = (nl == std::string::npos)
                                       ? std::string_view(text).substr(pos)
                                       : std::string_view(text).substr(pos, nl - pos);
        ++lineNo;

        size_t hash = rawLine.find('#');
        if (hash != std::string_view::npos) rawLine = rawLine.substr(0, hash);
        std::string line = trim(rawLine);

        if (!line.empty()) {
            if (line.front() == '[') {
                if (line.back() != ']') {
                    err = "line " + std::to_string(lineNo) + ": unclosed section header";
                    return false;
                }
                if (!curSection.empty()) {
                    if (!finalizeSection(curSection, curKv, out.globalSampling, out, err)) {
                        return false;
                    }
                }
                curSection = trim(std::string_view(line).substr(1, line.size() - 2));
                if (!validSectionName(curSection)) {
                    err = "line " + std::to_string(lineNo) + ": invalid section name";
                    return false;
                }
                if (!seenSections.insert(curSection).second) {
                    err = "line " + std::to_string(lineNo) + ": duplicate section [" + curSection + "]";
                    return false;
                }
                curKv.clear();
            } else {
                size_t split = 0;
                while (split < line.size() &&
                       !std::isspace(static_cast<unsigned char>(line[split]))) {
                    ++split;
                }
                std::string key = line.substr(0, split);
                std::string val = trim(std::string_view(line).substr(split));
                if (curSection.empty()) {
                    if (key == "sampling") {
                        int s = 0;
                        if (!parseInt(val, s) || s <= 0 || s > kMaxSamplingMs) {
                            err = "line " + std::to_string(lineNo) + ": invalid global sampling";
                            return false;
                        }
                        out.globalSampling = s;
                    } else if (key == "charger_offset") {
                        int c = 0;
                        if (!parseInt(val, c) || c < 0) {
                            err = "line " + std::to_string(lineNo) + ": invalid charger_offset";
                            return false;
                        }
                    } else if (key == "debug") {
                        // Optional global debug flag.
                    } else {
                        err = "line " + std::to_string(lineNo) + ": unknown global key '" + key + "'";
                        return false;
                    }
                } else {
                    if (!curKv.emplace(key, val).second) {
                        err = "line " + std::to_string(lineNo) + ": duplicate key '" + key +
                              "' in [" + curSection + "]";
                        return false;
                    }
                }
            }
        }

        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    if (!curSection.empty()) {
        if (!finalizeSection(curSection, curKv, out.globalSampling, out, err)) {
            return false;
        }
    }
    if (seenSections.empty()) {
        err = "config contains no sections";
        return false;
    }
    if (!out.hasPolledSensor) {
        err = "config has no active polled sensor (lockup risk)";
        return false;
    }
    return true;
}

bool ruleCovers(const MonitorRule& cand, const MonitorRule& base) {
    if (cand.sensor != base.sensor || cand.action != base.action ||
        cand.descending != base.descending) {
        return false;
    }
    if (cand.sampling > base.sampling) return false;
    if (!base.descending) {
        if (cand.threshold > base.threshold || cand.clear > base.clear) return false;
    } else {
        if (cand.threshold < base.threshold || cand.clear < base.clear) return false;
    }
    ActionDir dir = actionDirection(base.action);
    if (dir == ActionDir::LowerStricter) return cand.info <= base.info;
    if (dir == ActionDir::HigherStricter) return cand.info >= base.info;
    return true;
}

}  // namespace

ThermalConfigResult validateThermalConfigFile(const std::string& baselinePath,
                                              const std::string& candidatePath) {
    std::string baseText, candText, err;
    if (!readRegularFile(baselinePath, baseText, err)) return {false, "baseline: " + err};
    if (!readRegularFile(candidatePath, candText, err)) return {false, "candidate: " + err};

    ParsedConfig baseCfg, candCfg;
    if (!parseConfigText(baseText, baseCfg, err)) return {false, "baseline: " + err};
    if (!parseConfigText(candText, candCfg, err)) return {false, "candidate: " + err};

    if (baseCfg.globalSampling > 0 && candCfg.globalSampling > baseCfg.globalSampling) {
        return {false, "candidate global sampling is slower than baseline"};
    }

    for (const auto& baseRule : baseCfg.rules) {
        if (actionDirection(baseRule.action) == ActionDir::InfoOnly) continue;
        bool covered = false;
        for (const auto& candRule : candCfg.rules) {
            if (ruleCovers(candRule, baseRule)) {
                covered = true;
                break;
            }
        }
        if (!covered) {
            return {false, "candidate loosens or drops " + baseRule.sensor + "/" +
                               baseRule.action + " at " + std::to_string(baseRule.threshold) +
                               " mC (clr " + std::to_string(baseRule.clear) + ", info " +
                               std::to_string(baseRule.info) + ", sampling " +
                               std::to_string(baseRule.sampling) + " ms)"};
        }
    }
    return {true, {}};
}

std::string selectThermalConfig(const std::string& propValue,
                                const std::string& defaultPath,
                                const std::string& winPath,
                                std::string* reason) {
    if (propValue != "1") {
        if (reason) *reason = "persist.vendor.talkman.thermal_win is not 1";
        return defaultPath;
    }
    auto res = validateThermalConfigFile(defaultPath, winPath);
    if (res.ok) {
        if (reason) *reason = "validated opt-in thermal config";
        return winPath;
    }
    if (reason) *reason = "fallback to baseline: " + res.error;
    return defaultPath;
}

}  // namespace talkman
