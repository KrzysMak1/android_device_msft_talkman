/*
 * Host test of the talkman values in power/power-ext-cityman.cpp: perf lock
 * opcodes of the boosts and the vendor.power.touchboost property. Perfd,
 * properties and sysfs are faked; kgsl is absent, so the GPU floor is off.
 */
#include <assert.h>
#include <stdio.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "../../../power/power-ext-cityman.cpp"

static std::mutex gMutex;
static std::map<std::string, std::string> gProps;
static std::vector<int> gOpcodes;
static int gHandle = 0;

int property_set(const char* key, const char* value) {
    std::lock_guard<std::mutex> guard(gMutex);
    gProps[key] = value;
    return 0;
}
int property_get(const char*, char* value, const char*) { value[0] = 0; return 0; }
int32_t property_get_int32(const char*, int32_t fallback) { return fallback; }
const prop_info* __system_property_find(const char*) { return nullptr; }
uint32_t __system_property_serial(const prop_info*) { return 0; }
bool __system_property_wait(const prop_info*, uint32_t, uint32_t*, const struct timespec*) {
    pause(); /* the profile watcher is not under test */
    return false;
}
int interaction_with_handle(int, int, int num, int opt_list[]) {
    gOpcodes.insert(gOpcodes.end(), opt_list, opt_list + num);
    return ++gHandle;
}
void release_request(int) {}

static bool used(int opcode) {
    return std::find(gOpcodes.begin(), gOpcodes.end(), opcode) != gOpcodes.end();
}
static std::string touchboost() {
    std::lock_guard<std::mutex> guard(gMutex);
    return gProps["vendor.power.touchboost"];
}

int main() {
    using aidl::android::hardware::power::Mode;
    using aidl::android::hardware::power::impl::setDeviceSpecificMode;

    set_interactive_override(1);
    assert(touchboost() == "1");

    int fling = 1000;
    power_hint_override(POWER_HINT_INTERACTION, &fling);
    assert(used(0x209) && used(0x1F08));
    assert(!used(0x20C) && !used(0x20D));

    gOpcodes.clear();
    int launch = 1;
    power_hint_override(POWER_HINT_LAUNCH, &launch);
    assert(used(0x1E01) && used(0x209) && used(0x1F0C) && !used(0x20D));

    setDeviceSpecificMode(Mode::SUSTAINED_PERFORMANCE, true);
    assert(touchboost() == "0");
    set_interactive_override(0);
    setDeviceSpecificMode(Mode::SUSTAINED_PERFORMANCE, false);
    assert(touchboost() == "0"); /* screen still off */
    set_interactive_override(1);
    assert(touchboost() == "1");

    static_assert(kGpuFloorBalanced == 4 && kGpuFloorPerformance == 2, "MSM8992 levels");
    puts("OK");
    fflush(stdout);
    _exit(0); /* the watcher thread never returns */
}
