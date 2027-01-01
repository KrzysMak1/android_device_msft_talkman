/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

// Vibrator logic of the Lumia 950 (qpnp-haptic, ERM motor, timed_output).
// The HAL classes are thin wrappers around this. Plain C++17. The drive logic is
// that of the lineage-19.1 tree. This copy adds the completion of callbacks that
// AIDL asks for, so the two files differ.
//
// The drive levels follow the Windows driver of this phone
// (qchwnhaptics8994.sys with the ACPI method HWN1.HAPC: ERM, VibVmax100 2300 mV,
// direct mode acceleration 20 ms):
//  - a start from rest runs at the register maximum (3596 mV) for 20 ms. "Rest"
//    in Windows is only "not playing"; this HAL also wants 100 ms of standstill,
//  - full strength is then 17 register steps (1972 mV),
//  - strength i percent is trunc(i * 2300 / 116 / 100) steps.
// The click length comes from the Windows navigation bar (25 ms). The other
// effect lengths and the minimum pulse have no Windows counterpart. None of
// this was felt on a phone.

#pragma once

#include <pthread.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace talkman {
namespace vibrator {

// Step of the PMIC VMAX register. The kernel rounds down to it.
constexpr int kStepMv = 116;
// Motor voltages in mV. Only the start of a pulse goes to kOverdriveMv, for at
// most kMaxKickMs. Everything else stays at or below kFullLevelMv.
constexpr int kOverdriveMv = 31 * kStepMv;  // 3596, Windows register code 31
constexpr int kFullLevelMv = 17 * kStepMv;  // 1972, Windows intensity 100
constexpr int kVibMax100Mv = 2300;          // HAPC VibVmax100, scales intensity
// The Windows driver limits the acceleration time to 30 ms.
constexpr int kMaxKickMs = 30;
// Ceiling of the old mapping (legacy mode): the value of haptics.dtsi.
constexpr int kLegacyMaxMv = 2300;
// The kernel cuts every pulse at this length.
constexpr int kMaxOnMs = 15000;
// Standstill needed before the next overdrive (not in Windows). Without it a
// caller restarting the motor at once would keep it at 3596 mV. With it the
// overdrive is at most kMaxKickMs out of every kMaxKickMs + kKickRestMs.
constexpr int kKickRestMs = 100;
// A stretched pulse is not restarted before the motor had this long to stop.
constexpr int kMinGapMs = 30;
// A second pulse of an effect that is this late (suspend) is not played.
constexpr int kStaleStepMs = 200;
constexpr int kLegacyClickMs = 20;
// The clock drops the fraction of a millisecond; without this a callback could
// come just before the requested time, which VTS rejects.
constexpr int kCallbackSlackMs = 1;
// Extra kernel timer headroom while VMAX is at overdrive (safebrake mode;
// NOT 1:1 with Windows, which drives PMIC registers directly in kernel).
// Keeps qpnp-haptic's hrtimer from expiring and braking at kOverdriveMv
// before the HAL thread restores the normal VMAX level.
constexpr int kSafeBrakeGuardMs = 50;

constexpr int kFullAmplitude = 255;

struct Config {
    bool legacy = false;    // the lineage-19.1 behaviour from before this core
    int kickMs = 20;        // overdrive at the start from rest, 0 = off
    int minPulseMs = 20;    // shortest pulse of an on() request, 0 = off
    int effectScalePct = 100;
    bool safeBrake = false; // persist.vendor.vibrator.talkman.safebrake
};

// getter returns the property value, or an empty string if it is not set.
Config parseConfig(const std::function<std::string(const char*)>& getter);

// Numbered like the AIDL (and HIDL 1.3) Effect and EffectStrength enums.
enum class Effect : int32_t {
    CLICK = 0,
    DOUBLE_CLICK = 1,
    TICK = 2,
    THUD = 3,
    POP = 4,
    HEAVY_CLICK = 5,
    TEXTURE_TICK = 21,
};
enum class Strength : int32_t { LIGHT = 0, MEDIUM = 1, STRONG = 2 };

enum class Result { OK, UNSUPPORTED, BAD_VALUE, IO_ERROR };

// The files of the timed_output device: enable, vtg_level, vtg_min, vtg_default,
// vtg_max.
class NodeIo {
  public:
    virtual ~NodeIo() = default;
    virtual bool read(const char* node, std::string* value) = 0;
    virtual bool write(const char* node, const std::string& value) = 0;
    virtual bool writable(const char* node) = 0;
};

class SysfsIo : public NodeIo {
  public:
    explicit SysfsIo(std::string dir = "/sys/class/timed_output/vibrator");
    bool read(const char* node, std::string* value) override;
    bool write(const char* node, const std::string& value) override;
    bool writable(const char* node) override;

  private:
    const std::string mDir;
};

// Monotonic milliseconds.
class Clock {
  public:
    virtual ~Clock() = default;
    virtual int64_t nowMs() = 0;
};

class SteadyClock : public Clock {
  public:
    int64_t nowMs() override;
};

// Timed waits on CLOCK_MONOTONIC. wait_for of std::condition_variable in the
// Android libc++ waits on the wall clock, so setting the time back would delay
// the end of the overdrive and the callbacks.
class MonotonicCondition {
  public:
    MonotonicCondition();
    ~MonotonicCondition();
    MonotonicCondition(const MonotonicCondition&) = delete;
    MonotonicCondition& operator=(const MonotonicCondition&) = delete;

    void wait(std::unique_lock<std::mutex>& lock);
    void waitFor(std::unique_lock<std::mutex>& lock, int64_t ms);
    void notifyAll();

  private:
    pthread_cond_t mCond;
};

class Core {
  public:
    using Callback = std::function<void()>;

    // startThread = false: the caller drives the timers with runDue() (tests).
    Core(std::shared_ptr<NodeIo> io, std::shared_ptr<Clock> clock, const Config& config,
         bool startThread = true);
    ~Core();

    Core(const Core&) = delete;
    Core& operator=(const Core&) = delete;

    bool usable() const { return mUsable; }
    bool hasAmplitude() const { return mHasAmplitude; }

    // An accepted callback is completed once on natural completion, off(), or
    // replacement after the request deadline. Active overlap is undefined by
    // AIDL; service shutdown discards a pending callback. Callbacks are run and
    // released without the core's lock.
    Result on(uint32_t timeoutMs, Callback done = nullptr);
    Result off();
    Result setAmplitude(int amplitude);  // 1..255
    // totalMs is the length of the whole effect, 0 if it was not started.
    Result perform(int32_t effect, int32_t strength, uint32_t* totalMs, Callback done = nullptr);
    std::vector<Effect> supportedEffects() const;

    // Level written for an amplitude, in mV.
    int levelFor(int amplitude) const;

    // Runs the timers that are due. Returns the next deadline, or -1.
    int64_t runDue();

  private:
    struct Pulse {
        int ms;
        int amplitude;
    };

    void threadMain();
    int64_t nextDeadlineLocked() const;
    // Does the due work; returns the callback the caller has to run unlocked.
    Callback runDueLocked(int64_t now);
    bool startPulseLocked(int64_t now, int ms, int amplitude);
    bool writeLevelLocked(int mv);
    void endKickLocked(bool stopOnFail = true);
    void stoppedLocked(int64_t now);
    bool writeEnableLocked(int ms);
    // Detach the old callback while clearing its timers; release/run it unlocked.
    Callback clearTimersLocked();

    const std::shared_ptr<NodeIo> mIo;
    const std::shared_ptr<Clock> mClock;
    const Config mConfig;

    bool mUsable = false;
    bool mHasAmplitude = false;
    int mMinMv = kStepMv;
    int mFullMv = kFullLevelMv;
    int mOverdriveMv = 0;  // 0: vtg_max unknown, no overdrive
    int mLegacyFullMv = kLegacyMaxMv;

    std::mutex mLock;
    MonotonicCondition mWake;
    bool mStop = false;

    int mAmplitude = kFullAmplitude;  // set by setAmplitude()
    int mTarget = kFullAmplitude;     // of the running pulse, used after the kick
    bool mFollow = false;             // setAmplitude() changes the running pulse
    // When the motor stops or stopped; -1: it has not run.
    int64_t mEnd = -1;
    int64_t mRequestEnd = -1;         // when the caller expects it to stop
    int64_t mStretchedEnd = -1;       // end of a pulse made longer by minPulseMs
    // Set while vtg_level is at the overdrive level; it must then go back.
    int64_t mKickAt = -1;
    // Set when enable was armed past mEnd to guard overdrive braking.
    bool mKernelGuard = false;
    int64_t mStepAt = -1;             // start mStep (second click)
    Pulse mStep{};
    int64_t mDoneAt = -1;
    Callback mDone;

    std::thread mThread;
};

}  // namespace vibrator
}  // namespace talkman
