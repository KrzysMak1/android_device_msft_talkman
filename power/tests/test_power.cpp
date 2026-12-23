/* Host tests of Power.cpp with the shipped powerhint.xml. See run.sh. */
#include <Power.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <string>
#include <thread>

#include "fake_sysfs.h"

/* Power.cpp is built with -DloadPowerHintConfig=loadTestHintConfig. */
namespace talkman {
namespace power {
bool loadTestHintConfig(const char *, PowerHintConfig *out) {
#undef loadPowerHintConfig
    return loadPowerHintConfig(getenv("POWERHINT_XML"), out);
}
}  // namespace power
}  // namespace talkman

using android::hardware::power::V1_0::PowerHint;
using android::hardware::power::V1_0::implementation::Power;

#define CPU "/sys/devices/system/cpu/"
static const char *kLMin = CPU "cpu0/cpufreq/scaling_min_freq";
static const char *kLMax = CPU "cpu0/cpufreq/scaling_max_freq";
static const char *kBMin = CPU "cpu4/cpufreq/scaling_min_freq";
static const char *kBMax = CPU "cpu4/cpufreq/scaling_max_freq";
static const char *kPerf = "/sys/module/msm_performance/parameters/cpu_max_freq";
static const char *kGMin = "/sys/class/kgsl/kgsl-3d0/min_pwrlevel";
static const char *kGMax = "/sys/class/kgsl/kgsl-3d0/max_pwrlevel";
static const char *kWorker = "persist.vendor.camera.talkman.re16.arcworker";
static const char *kBoost = "vendor.camera.talkman.arcboost";

static int gFailed;
static const char *gName;
static std::string gRoot;

static void expect(const char *node, const char *want, int line) {
    std::string got = fake::get(node);
    if (got != want) {
        printf("FAIL %s (line %d): %s = \"%s\", want \"%s\"\n", gName, line, node, got.c_str(),
               want);
        gFailed++;
    }
}
#define EXPECT(node, want) expect(node, want, __LINE__)
#define CHECK(cond)                                                \
    do {                                                           \
        if (!(cond)) {                                             \
            printf("FAIL %s (line %d): %s\n", gName, __LINE__, #cond); \
            gFailed++;                                             \
        }                                                          \
    } while (0)

static void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

static void reset(const char *name) {
    static int n;
    gName = name;
    fake::init(gRoot + "/" + std::to_string(n++));
    const char *nodes[] = {kLMin, kBMin,
                           CPU "cpu0/cpufreq/interactive/hispeed_freq",
                           CPU "cpu4/cpufreq/interactive/hispeed_freq",
                           "/sys/module/cpu_boost/parameters/input_boost_freq",
                           "/sys/module/cpu_boost/parameters/input_boost_ms",
                           "/sys/class/kgsl/kgsl-3d0/default_pwrlevel"};
    for (const char *p : nodes)
        fake::set(p, "0");
    fake::set(kLMax, "1440000");
    fake::set(kBMax, "1824000");
    fake::set(CPU "cpu4/cpufreq/cpuinfo_max_freq", "1824000");
    fake::set(kPerf, "4:4294967295 5:4294967295 ");
    fake::set(kGMin, "5");
    fake::set(kGMax, "0");
}

/* What init.talkman.camera.rc does when arcboost changes. */
static void initArcboost(bool on) {
    fake::setProp(kBoost, on ? "1" : "0");
    fake::set(kLMin, on ? "1248000" : "384000");
    fake::set(kBMin, on ? "1248000" : "384000");
    fake::set(kGMin, on ? "2" : "5");
}

static void expectFloors(const char *little, const char *big, const char *gpu, int line) {
    expect(kLMin, little, line);
    expect(kBMin, big, line);
    expect(kGMin, gpu, line);
}
#define FLOORS(l, b, g) expectFloors(l, b, g, __LINE__)

static void testInteractionExpiryInArcboost() {
    reset("interaction expiry during arcboost");
    Power p;
    FLOORS("384000", "384000", "5");
    fake::setProp(kWorker, "1");
    p.powerHint(PowerHint::INTERACTION, 200); /* the shutter tap */
    initArcboost(true);
    sleepMs(600);
    FLOORS("1248000", "1248000", "2");
    initArcboost(false);
    p.powerHint(PowerHint::INTERACTION, 200);
    sleepMs(600);
    FLOORS("384000", "384000", "5");
}

static void testArcworkerOff() {
    reset("arcboost without arcworker");
    Power p;
    fake::setProp(kWorker, "0");
    fake::setProp(kBoost, "1");
    p.powerHint(PowerHint::INTERACTION, 200);
    FLOORS("960000", "1248000", "4");
    sleepMs(600);
    FLOORS("384000", "384000", "5");
}

static void testStrongerStates() {
    reset("screen off and LOW_POWER win over arcboost");
    Power p;
    fake::setProp(kWorker, "1");
    initArcboost(true);
    p.powerHint(PowerHint::SUSTAINED_PERFORMANCE, 1);
    FLOORS("1248000", "1248000", "2");
    EXPECT(kGMax, "1");
    p.powerHint(PowerHint::SUSTAINED_PERFORMANCE, 0);
    p.powerHint(PowerHint::LOW_POWER, 1);
    FLOORS("960000", "768000", "5"); /* floors stay under the ceilings */
    EXPECT(kGMax, "5");
    p.powerHint(PowerHint::LOW_POWER, 0);
    EXPECT(kGMax, "0");
    /* The LOW_POWER cap on cpu0 must not outlive the mode. */
    EXPECT(kLMax, "1440000");
    FLOORS("1248000", "1248000", "2");
    p.setInteractive(false);
    FLOORS("384000", "384000", "5");
}

static void testLowPowerDuringInteraction() {
    reset("LOW_POWER on/off during interaction");
    Power p;
    p.powerHint(PowerHint::INTERACTION, 5000);
    FLOORS("960000", "1248000", "4");
    p.powerHint(PowerHint::LOW_POWER, 1);
    EXPECT(kBMax, "768000");
    EXPECT(kLMax, "960000");
    EXPECT(kPerf, "4:768000 5:768000");
    EXPECT(kGMax, "5");
    FLOORS("960000", "768000", "5");
    p.powerHint(PowerHint::LOW_POWER, 0);
    EXPECT(kBMax, "1824000");
    EXPECT(kPerf, "4:1824000 5:1824000");
    EXPECT(kGMax, "0");
    FLOORS("960000", "1248000", "4");
}

static void testArcboostRace(bool start) {
    reset(start ? "arcboost starts during a commit" : "arcboost ends during a commit");
    Power p;
    fake::setProp(kWorker, "1");
    if (start) {
        fake::afterWrite(kLMin, "960000", [] { initArcboost(true); });
        p.powerHint(PowerHint::INTERACTION, 5000);
        FLOORS("1248000", "1248000", "2");
    } else {
        initArcboost(true);
        fake::afterWrite(kLMin, "1248000", [] { initArcboost(false); });
        p.powerHint(PowerHint::LOW_POWER, 0);
        FLOORS("384000", "384000", "5");
    }
}

static void testRepeatedInteraction() {
    reset("repeated interaction");
    Power p;
    p.powerHint(PowerHint::INTERACTION, 600);
    int before = fake::writes();
    sleepMs(300);
    for (int i = 0; i < 20; i++)
        p.powerHint(PowerHint::INTERACTION, 800); /* deadline: t+1100 */
    p.powerHint(PowerHint::INTERACTION, 10);      /* must not shorten */
    CHECK(fake::writes() == before);
    sleepMs(500); /* t+800, past the first deadline */
    FLOORS("960000", "1248000", "4");
    CHECK(fake::writes() == before);
    sleepMs(800); /* t+1600 */
    FLOORS("384000", "384000", "5");
}

static void testRepeatedLaunch() {
    reset("repeated launch");
    Power p;
    p.powerHint(PowerHint::LAUNCH, 1);
    int before = fake::writes();
    p.powerHint(PowerHint::LAUNCH, 1);
    CHECK(fake::writes() == before);
    FLOORS("960000", "1248000", "4");
    p.powerHint(PowerHint::LAUNCH, 0);
    FLOORS("384000", "384000", "5");
}

static void testThermalCapSurvives() {
    reset("external cap survives a touch");
    Power p;
    fake::set(kLMax, "1248000");
    fake::set(kBMax, "960000");
    fake::set(kPerf, "4:960000 5:960000 ");
    fake::set(kGMax, "3");
    p.powerHint(PowerHint::INTERACTION, 100);
    sleepMs(400);
    p.powerHint(PowerHint::INTERACTION, 100);
    EXPECT(kBMax, "960000");
    EXPECT(kPerf, "4:960000 5:960000 ");
    EXPECT(kGMax, "3");
    EXPECT(kLMax, "1248000");
}

/* init.talkman.power.sh ends with looser values than the first commit. */
static void testBootScript() {
    reset("boot script after the first commit");
    Power p;
    EXPECT(kPerf, "4:1824000 5:1824000");
    fake::set(kPerf, "4:4294967295 5:4294967295 ");
    fake::set(kBMax, "1958400"); /* never leave more than the A57 ceiling */
    p.powerHint(PowerHint::INTERACTION, 100);
    EXPECT(kPerf, "4:1824000 5:1824000");
    EXPECT(kBMax, "1824000");
}

static void testFailedMaxRetried() {
    reset("failed max write is retried");
    fake::failWrites(kBMax, true);
    fake::failWrites(kPerf, true);
    fake::failWrites(kGMax, true);
    fake::set(kBMax, "960000");
    fake::set(kPerf, "4:960000 5:960000 ");
    fake::set(kGMax, "3");
    Power p;
    EXPECT(kBMax, "960000");
    fake::failWrites(kBMax, false);
    fake::failWrites(kPerf, false);
    fake::failWrites(kGMax, false);
    p.powerHint(PowerHint::INTERACTION, 100);
    EXPECT(kBMax, "1824000");
    EXPECT(kPerf, "4:1824000 5:1824000");
    EXPECT(kGMax, "0");
}

static void testMissingNodeAtStart() {
    reset("max node missing at start");
    fake::remove(kBMax);
    Power p;
    fake::set(kBMax, "960000");
    p.powerHint(PowerHint::INTERACTION, 100);
    EXPECT(kBMax, "1824000");
}

int main(int, char **) {
    char dir[] = "/tmp/powertest.XXXXXX";
    if (!getenv("POWERHINT_XML") || !mkdtemp(dir)) {
        fprintf(stderr, "POWERHINT_XML unset or mkdtemp failed\n");
        return 2;
    }
    gRoot = dir;

    testInteractionExpiryInArcboost();
    testArcworkerOff();
    testStrongerStates();
    testLowPowerDuringInteraction();
    testArcboostRace(true);
    testArcboostRace(false);
    testRepeatedInteraction();
    testRepeatedLaunch();
    testThermalCapSurvives();
    testBootScript();
    testFailedMaxRetried();
    testMissingNodeAtStart();

    std::string rm = "rm -rf " + gRoot;
    if (system(rm.c_str()) != 0)
        return 2;
    printf("%s (%d failed checks)\n", gFailed ? "FAILED" : "PASSED", gFailed);
    return gFailed ? 1 : 0;
}
