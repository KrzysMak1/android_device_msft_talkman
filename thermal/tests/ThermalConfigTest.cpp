#include "../ThermalConfig.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace {

void writeText(const std::string& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    assert(f.good());
    f << text;
    f.close();
    assert(f.good());
}

std::string readText(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    assert(f.good());
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::string replaceOnce(std::string s, const std::string& from, const std::string& to) {
    size_t pos = s.find(from);
    assert(pos != std::string::npos);
    s.replace(pos, from.size(), to);
    return s;
}

}  // namespace

int main() {
    const std::string baselinePath = "device/configs/thermal-engine-talkman.conf";
    const std::string baselineText = readText(baselinePath);

    char dirTemplate[] = "/tmp/talkman-tcfg.XXXXXX";
    char* dirPtr = mkdtemp(dirTemplate);
    assert(dirPtr != nullptr);
    const std::string dir(dirPtr);

    auto makePath = [&](const std::string& name) { return dir + "/" + name; };

    // 1. Default OFF: unset, "0", "2", "true" always select baseline even if win file is valid.
    const std::string validCopy = makePath("valid-copy.conf");
    writeText(validCopy, baselineText);
    assert(talkman::selectThermalConfig("", baselinePath, validCopy) == baselinePath);
    assert(talkman::selectThermalConfig("0", baselinePath, validCopy) == baselinePath);
    assert(talkman::selectThermalConfig("2", baselinePath, validCopy) == baselinePath);
    assert(talkman::selectThermalConfig("true", baselinePath, validCopy) == baselinePath);

    // 2. Opt-in ON with missing win file -> falls back to baseline.
    std::string reason;
    const std::string missing = makePath("does-not-exist.conf");
    assert(talkman::selectThermalConfig("1", baselinePath, missing, &reason) == baselinePath);
    assert(reason.find("fallback") != std::string::npos);

    // 3. Opt-in ON with identical baseline copy -> valid, selects win file.
    assert(talkman::selectThermalConfig("1", baselinePath, validCopy, &reason) == validCopy);

    // 3b. Real thermal-engine-talkman-win.conf: OFF selects baseline, ON validates & selects win.
    const std::string realWinPath = "device/configs/thermal-engine-talkman-win.conf";
    const std::string realWinText = readText(realWinPath);
    assert(talkman::selectThermalConfig("", baselinePath, realWinPath) == baselinePath);
    assert(talkman::selectThermalConfig("0", baselinePath, realWinPath) == baselinePath);
    assert(talkman::selectThermalConfig("1", baselinePath, realWinPath, &reason) == realWinPath);
    assert(talkman::validateThermalConfigFile(baselinePath, realWinPath).ok);

    // 3c. Mutating the real win config to drop or loosen each baseline rule MUST be rejected.
    auto expectRealWinReject = [&](const std::string& name, const std::string& mutated) {
        const std::string p = makePath(name);
        writeText(p, mutated);
        auto res = talkman::validateThermalConfigFile(baselinePath, p);
        assert(!res.ok);
        std::string r;
        assert(talkman::selectThermalConfig("1", baselinePath, p, &r) == baselinePath);
    };
    // Remove each of the 5 baseline CPU shutdown sections from realWinText.
    for (const std::string& sec : {"[CPU0_MONITOR]", "[CPU2_MONITOR]", "[CPU3_MONITOR]",
                                   "[CPU4_MONITOR]", "[CPU5_MONITOR]"}) {
        size_t pos = realWinText.find(sec);
        assert(pos != std::string::npos);
        size_t next = realWinText.find("\n[", pos + 1);
        std::string dropped = realWinText.substr(0, pos) +
                              (next == std::string::npos ? std::string() : realWinText.substr(next + 1));
        expectRealWinReject("drop-" + sec.substr(1, sec.size() - 2) + ".conf", dropped);
    }
    // Loosen baseline skin rules inside realWinText (CLUSTER1, CLUSTER0, GPU).
    expectRealWinReject("realwin-looser-c1-t.conf",
                        replaceOnce(realWinText, "48000    51000    52000    54000    56000",
                                    "49000    51000    52000    54000    56000"));
    expectRealWinReject("realwin-looser-c1-f.conf",
                        replaceOnce(realWinText, "1632000  1440000  1248000  768000   384000",
                                    "1689600  1440000  1248000  768000   384000"));
    expectRealWinReject("realwin-looser-c0-f.conf",
                        replaceOnce(realWinText, "1248000  960000   672000   384000",
                                    "1440000  1440000  672000   384000"));
    expectRealWinReject("realwin-looser-gpu-f.conf",
                        replaceOnce(realWinText, "490000000 450000000 300000000 180000000",
                                    "490000000 490000000 300000000 180000000"));
    // Compare realWinPath against itself when dropping any added Windows section -> rejected.
    for (const std::string& sec : {"[EMMC-CLUSTER1]", "[EMMC-CLUSTER0]", "[EMMC-GPU]",
                                   "[PMIC-THROTTLE]", "[PMIC-SHUTDOWN]",
                                   "[CPU0_WIN_THROTTLE]", "[CPU2_WIN_CLUSTER1]",
                                   "[CPU2_WIN_CLUSTER0]", "[CPU2_WIN_EMERG_GPU]",
                                   "[CPU3_WIN_THROTTLE]", "[CPU4_WIN_THROTTLE]",
                                   "[CPU5_WIN_THROTTLE]", "[TSENS0_WIN_MONITOR]",
                                   "[TSENS1_WIN_MONITOR]", "[POP_MEM_WIN_CRIT]",
                                   "[TSENS3_WIN_MONITOR]", "[TSENS4_WIN_CRIT]",
                                   "[TSENS5_WIN_MONITOR]", "[TSENS11_WIN_MONITOR]",
                                   "[GPU_WIN_MONITOR]"}) {
        size_t pos = realWinText.find(sec);
        assert(pos != std::string::npos);
        size_t next = realWinText.find("\n[", pos + 1);
        std::string dropped = realWinText.substr(0, pos) +
                              (next == std::string::npos ? std::string() : realWinText.substr(next + 1));
        const std::string p = makePath("drop-win-" + sec.substr(1, sec.size() - 2) + ".conf");
        writeText(p, dropped);
        assert(!talkman::validateThermalConfigFile(realWinPath, p).ok);
    }

    // 4. Opt-in ON with strictly tighter thresholds, caps, and extra valid sensor -> selects win file.
    std::string stricterText = baselineText;
    stricterText = replaceOnce(stricterText, "48000    52000    56000", "46000    50000    54000");
    stricterText = replaceOnce(stricterText, "45000    49000    53000", "43000    47000    51000");
    stricterText = replaceOnce(stricterText, "1632000  1344000  960000", "1536000  1248000  960000");
    stricterText += "\n[EXTRA-EMMC]\n"
                    "algo_type monitor\n"
                    "sensor emmc_therm\n"
                    "sampling 2000\n"
                    "thresholds 55000\n"
                    "thresholds_clr 52000\n"
                    "actions cluster1\n"
                    "action_info 1344000\n";
    const std::string stricter = makePath("stricter.conf");
    writeText(stricter, stricterText);
    assert(talkman::selectThermalConfig("1", baselinePath, stricter, &reason) == stricter);

    // 5. Failing cases: every single one MUST be rejected and fall back to baseline.
    auto expectReject = [&](const std::string& name, const std::string& text) {
        const std::string p = makePath(name);
        writeText(p, text);
        std::string r;
        auto res = talkman::validateThermalConfigFile(baselinePath, p);
        assert(!res.ok);
        assert(talkman::selectThermalConfig("1", baselinePath, p, &r) == baselinePath);
    };

    // Empty file.
    expectReject("empty.conf", "");
    // Looser trip threshold (48000 -> 49000).
    expectReject("looser-trip.conf",
                 replaceOnce(baselineText, "48000    52000    56000", "49000    52000    56000"));
    // Looser clear threshold (45000 -> 46000).
    expectReject("looser-clr.conf",
                 replaceOnce(baselineText, "45000    49000    53000", "46000    49000    53000"));
    // Looser frequency cap (1632000 -> 1728000).
    expectReject("looser-freq.conf",
                 replaceOnce(baselineText, "1632000  1344000  960000", "1728000  1344000  960000"));
    // Looser shutdown delay (0 -> 5000).
    expectReject("looser-shutdown.conf",
                 replaceOnce(baselineText, "action_info      0", "action_info      5000"));
    // Slower section sampling (1000 -> 2000).
    expectReject("slower-sampling.conf",
                 replaceOnce(baselineText, "sampling         1000", "sampling         2000"));
    // Dropped section (remove [SKIN-GPU]).
    expectReject("dropped-gpu.conf", baselineText.substr(0, baselineText.find("[SKIN-GPU]")));
    // Open thermistor quiet_therm.
    expectReject("open-quiet.conf",
                 baselineText + "\n[BAD-QUIET]\nalgo_type monitor\nsensor quiet_therm\n"
                                "sampling 2000\nthresholds 45000\nthresholds_clr 42000\n"
                                "actions cluster1\naction_info 1248000\n");
    // Open thermistor pa_therm1.
    expectReject("open-pa1.conf",
                 baselineText + "\n[BAD-PA1]\nalgo_type monitor\nsensor pa_therm1\n"
                                "sampling 2000\nthresholds 45000\nthresholds_clr 42000\n"
                                "actions cluster1\naction_info 1248000\n");
    // Unsupported pid algo.
    expectReject("pid-algo.conf",
                 baselineText + "\n[BAD-PID]\nalgo_type pid\nsensor msm_therm\n"
                                "sampling 2000\ndevice cluster1\nset_point 50000\n"
                                "set_point_clr 47000\n");
    // Malformed header.
    expectReject("malformed-hdr.conf", baselineText + "\n[UNCLOSED\nalgo_type monitor\n");
    // Whole-degree typo (52 instead of 52000).
    expectReject("deg-typo.conf",
                 replaceOnce(baselineText, "52000     56000", "52        56"));
    // Embedded NUL byte.
    std::string withNul = baselineText;
    withNul.push_back('\0');
    expectReject("nul.conf", withNul);

    // Symlink to valid config must be rejected (O_NOFOLLOW).
    const std::string sym = makePath("symlink.conf");
    assert(symlink(validCopy.c_str(), sym.c_str()) == 0);
    assert(talkman::selectThermalConfig("1", baselinePath, sym, &reason) == baselinePath);

    // Clean up temporary directory.
    std::string cmd = "rm -rf '" + dir + "'";
    assert(std::system(cmd.c_str()) == 0);

    std::cout << "PASS thermal config selector, strictness, open-sensor, syntax and symlink checks\n";
    return 0;
}
