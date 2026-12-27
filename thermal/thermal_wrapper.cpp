// NOT 1:1 with Windows. Opt-in thermal-engine config selector for Talkman.
// Off by default; persist.vendor.talkman.thermal_win=1 selects
// /vendor/etc/thermal-engine-talkman-win.conf only if present and validated
// stricter-or-equal against /vendor/etc/thermal-engine-talkman.conf.

#include "BoardGuard.h"
#include "ThermalConfig.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/system_properties.h>
#include <signal.h>
#include <unistd.h>

#define LOG_TAG "ThermalWrapper"
#include <log/log.h>

namespace {

constexpr const char* kThermalEngineBin = "/vendor/bin/thermal-engine";
constexpr const char* kDefaultConfig = "/vendor/etc/thermal-engine-talkman.conf";
constexpr const char* kWinConfig = "/vendor/etc/thermal-engine-talkman-win.conf";
constexpr const char* kSwitchProp = "persist.vendor.talkman.thermal_win";

// Child process, killed with thermal-engine. Powers off at the critical limits
// of Windows, as the owner chose on 27.12.2026. Never returns.
[[noreturn]] void boardGuard(pid_t parent) {
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (getppid() != parent) _exit(0);
    // init's listening sockets belong to thermal-engine only
    for (int fd = 3; fd < 1024; ++fd) close(fd);

    struct Zone {
        const talkman::Critical& limit;
        talkman::BoardGuard guard{limit};
        std::string path{};
        int wait = 0;
    } zones[] = {{talkman::kCritical[0]}, {talkman::kCritical[1]}, {talkman::kCritical[2]}};
    static_assert(sizeof(zones) / sizeof(zones[0]) ==
                  sizeof(talkman::kCritical) / sizeof(talkman::kCritical[0]));
    for (;;) {
        int next = 5;
        for (Zone& z : zones) {
            if (z.wait <= 0) {
                int celsius = 0;
                bool ok = !z.path.empty() && talkman::readCelsius(z.path, &celsius);
                if (!ok) z.path = talkman::findZone("/sys/class/thermal", z.limit.zone);
                if (z.guard.sample(ok, celsius)) {
                    ALOGE("%s at %d C (Windows critical limit %d C): power off", z.limit.zone,
                          celsius, z.limit.celsius);
                    sync();
                    reboot(RB_POWER_OFF);  // as thermal-engine's own shutdown action
                    ALOGE("power off failed: %s", std::strerror(errno));
                }
                z.wait = z.guard.interval();
            }
            next = std::min(next, z.wait);
        }
        sleep(next);
        for (Zone& z : zones) z.wait -= next;
    }
}

}  // namespace

int main() {
    char prop[PROP_VALUE_MAX] = {};
    __system_property_get(kSwitchProp, prop);

    std::string reason;
    std::string selected =
        talkman::selectThermalConfig(prop, kDefaultConfig, kWinConfig, &reason);

    if (selected == kWinConfig) {
        // Before the first log line: the child closes the descriptors it inherits.
        const pid_t self = getpid();
        const pid_t child = fork();
        if (child == 0) boardGuard(self);
        ALOGI("Launching thermal-engine with %s (%s)", selected.c_str(), reason.c_str());
        if (child < 0) ALOGE("no critical temperature guard: %s", std::strerror(errno));
    } else if (std::string(prop) == "1") {
        ALOGW("Opt-in thermal config rejected (%s); using %s", reason.c_str(), selected.c_str());
    }

    char* const argv[] = {
        const_cast<char*>(kThermalEngineBin),
        const_cast<char*>("-c"),
        const_cast<char*>(selected.c_str()),
        nullptr,
    };
    execv(kThermalEngineBin, argv);
    ALOGE("execv(%s, -c %s) failed: %s", kThermalEngineBin, selected.c_str(),
          std::strerror(errno));
    return 127;
}
