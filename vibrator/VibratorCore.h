/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

// Vibrator logic of the Lumia 950 (qpnp-haptic, ERM motor, timed_output).
// The HAL classes are thin wrappers around this. Plain C++17, and the same
// file in the lineage-19.1 and lineage-24.0 device trees: keep them identical.
//
// All levels, durations and effects are engineering estimates. None of them
// was felt on a phone, and they do not copy the Windows behaviour.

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

// Motor voltages in mV. Nothing is ever written above kMaxLevelMv, which is
// the designed peak of the motor (haptics.dtsi). vtg_max (3596) is not used.
constexpr int kMaxLevelMv = 2300;
// Step of the PMIC VMAX register. The kernel rounds down to it.
constexpr int kStepMv = 116;
// The kernel cuts every pulse at this length.
constexpr int kMaxOnMs = 15000;
// A stretched pulse is not restarted before the motor had this long to stop.
constexpr int kMinGapMs = 30;
// A second pulse of an effect that is this late (suspend) is not played.
constexpr int kStaleStepMs = 200;
constexpr int kLegacyClickMs = 20;
// The clock drops the fraction of a millisecond; without this a callback could
// come just before the requested time, which VTS rejects.
constexpr int kCallbackSlackMs = 1;

constexpr int kFullAmplitude = 255;

struct Config {
    bool legacy = false;    // the lineage-19.1 behaviour from before this core
    int holdMv = 1392;      // level of amplitude 1
    int kickMs = 50;        // full level at the start of a longer pulse, 0 = off
    int minPulseMs = 40;    // shortest pulse of an on() request, 0 = off
    int effectScalePct = 100;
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

// The files of the timed_output device: enable, vtg_level, vtg_min, vtg_default.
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
// existing monotonic sequencer and callback deadlines.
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
    // AIDL; service shutdown discards a pending callback. Invocation is unlocked.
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
    bool writeEnableLocked(int ms);
    // Detach the old callback while clearing its timers; release/run it unlocked.
    Callback clearTimersLocked();

    const std::shared_ptr<NodeIo> mIo;
    const std::shared_ptr<Clock> mClock;
    const Config mConfig;

    bool mUsable = false;
    bool mHasAmplitude = false;
    int mMinMv = kStepMv;
    int mFullMv = kMaxLevelMv;
    int mHoldMv = 0;

    std::mutex mLock;
    MonotonicCondition mWake;
    bool mStop = false;

    int mAmplitude = kFullAmplitude;  // set by setAmplitude()
    int mTarget = kFullAmplitude;     // of the running pulse, used after the kick
    bool mFollow = false;             // setAmplitude() changes the running pulse
    int64_t mEnd = -1;                // the motor stops here
    int64_t mRequestEnd = -1;         // when the caller expects it to stop
    int64_t mStretchedEnd = -1;       // end of a pulse made longer by minPulseMs
    int64_t mKickAt = -1;             // drop from full level to mTarget
    int64_t mStepAt = -1;             // start mStep (second click)
    Pulse mStep{};
    int64_t mDoneAt = -1;
    Callback mDone;

    std::thread mThread;
};

}  // namespace vibrator
}  // namespace talkman
