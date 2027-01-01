/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

// See VibratorCore.h. Same file in the lineage-19.1 and lineage-24.0 trees.

#define LOG_TAG "VibratorCore"

#include "VibratorCore.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>

#ifdef __ANDROID__
#include <log/log.h>
#define VIB_LOGE(...) ALOGE(__VA_ARGS__)
#else
#include <cstdio>
#define VIB_LOGE(...) (fprintf(stderr, "vibrator: " __VA_ARGS__), fputc('\n', stderr))
#endif

namespace talkman {
namespace vibrator {

namespace {

constexpr char kEnable[] = "enable";
constexpr char kLevel[] = "vtg_level";
constexpr char kVtgMin[] = "vtg_min";
constexpr char kVtgDefault[] = "vtg_default";

// Digits only; anything else is rejected.
bool parseNumber(const std::string& text, int* out) {
    if (text.empty() || text.size() > 6) return false;
    int value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    *out = value;
    return true;
}

// A sysfs number with its newline.
bool readNumber(NodeIo& io, const char* node, int* out) {
    std::string text;
    if (!io.read(node, &text)) return false;
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
    return parseNumber(text, out);
}

void readProperty(const std::function<std::string(const char*)>& getter, const char* name, int low,
                  int high, int* out) {
    const std::string text = getter(name);
    if (text.empty()) return;
    int value = 0;
    if (!parseNumber(text, &value) || value < low || value > high) {
        VIB_LOGE("%s=%s is not in %d..%d, using %d", name, text.c_str(), low, high, *out);
        return;
    }
    *out = value;
}

struct EffectEntry {
    Effect effect;
    int ms[3];         // per Strength
    int amplitude[3];  // level after the kick
    int repeatGapMs;   // >0: a second identical pulse after this pause
};

// Strength is mostly the length: below the kick time an ERM is only spinning
// up, so a shorter pulse at full level is a weaker one. THUD is long and soft.
constexpr EffectEntry kEffects[] = {
        {Effect::CLICK, {40, 50, 60}, {255, 255, 255}, 0},
        {Effect::DOUBLE_CLICK, {40, 50, 60}, {255, 255, 255}, 100},
        {Effect::TICK, {30, 35, 40}, {255, 255, 255}, 0},
        {Effect::THUD, {90, 120, 150}, {64, 128, 192}, 0},
        {Effect::POP, {35, 45, 55}, {255, 255, 255}, 0},
        {Effect::HEAVY_CLICK, {60, 75, 90}, {255, 255, 255}, 0},
        {Effect::TEXTURE_TICK, {25, 30, 35}, {255, 255, 255}, 0},
};
constexpr int kShortestEffectMs = 10;

}  // namespace

Config parseConfig(const std::function<std::string(const char*)>& getter) {
    Config config;
    const std::string legacy = getter("ro.vendor.talkman.vib.legacy");
    config.legacy = legacy == "1" || legacy == "true";
    readProperty(getter, "ro.vendor.talkman.vib.hold_mv", kStepMv, 19 * kStepMv, &config.holdMv);
    readProperty(getter, "ro.vendor.talkman.vib.kick_ms", 0, 200, &config.kickMs);
    readProperty(getter, "ro.vendor.talkman.vib.min_pulse_ms", 0, 100, &config.minPulseMs);
    readProperty(getter, "ro.vendor.talkman.vib.effect_scale_pct", 50, 200,
                 &config.effectScalePct);
    return config;
}

SysfsIo::SysfsIo(std::string dir) : mDir(std::move(dir)) {}

bool SysfsIo::read(const char* node, std::string* value) {
    const std::string path = mDir + "/" + node;
    int fd = TEMP_FAILURE_RETRY(open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (fd < 0) return false;
    char buf[32];
    ssize_t n = TEMP_FAILURE_RETRY(::read(fd, buf, sizeof(buf)));
    close(fd);
    if (n <= 0) return false;
    value->assign(buf, n);
    return true;
}

bool SysfsIo::write(const char* node, const std::string& value) {
    const std::string path = mDir + "/" + node;
    int fd = TEMP_FAILURE_RETRY(open(path.c_str(), O_WRONLY | O_CLOEXEC));
    if (fd < 0) return false;
    ssize_t n = TEMP_FAILURE_RETRY(::write(fd, value.data(), value.size()));
    close(fd);
    return n == static_cast<ssize_t>(value.size());
}

bool SysfsIo::writable(const char* node) {
    const std::string path = mDir + "/" + node;
    int fd = TEMP_FAILURE_RETRY(open(path.c_str(), O_WRONLY | O_CLOEXEC));
    if (fd < 0) return false;
    close(fd);
    return true;
}

int64_t SteadyClock::nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
}

MonotonicCondition::MonotonicCondition() {
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&mCond, &attr);
    pthread_condattr_destroy(&attr);
}

MonotonicCondition::~MonotonicCondition() {
    pthread_cond_destroy(&mCond);
}

void MonotonicCondition::wait(std::unique_lock<std::mutex>& lock) {
    pthread_cond_wait(&mCond, lock.mutex()->native_handle());
}

void MonotonicCondition::waitFor(std::unique_lock<std::mutex>& lock, int64_t ms) {
    timespec at{};
    clock_gettime(CLOCK_MONOTONIC, &at);
    at.tv_sec += ms / 1000;
    at.tv_nsec += (ms % 1000) * 1000000;
    if (at.tv_nsec >= 1000000000) {
        ++at.tv_sec;
        at.tv_nsec -= 1000000000;
    }
    pthread_cond_timedwait(&mCond, lock.mutex()->native_handle(), &at);
}

void MonotonicCondition::notifyAll() {
    pthread_cond_broadcast(&mCond);
}

Core::Core(std::shared_ptr<NodeIo> io, std::shared_ptr<Clock> clock, const Config& config,
           bool startThread)
    : mIo(std::move(io)), mClock(std::move(clock)), mConfig(config) {
    mUsable = mIo->writable(kEnable);
    if (!mUsable) VIB_LOGE("enable node missing or not writable (%s)", strerror(errno));
    mHasAmplitude = mUsable && mIo->writable(kLevel);

    int value = 0;
    if (readNumber(*mIo, kVtgMin, &value) && value > 0 && value <= kMaxLevelMv) mMinMv = value;
    if (readNumber(*mIo, kVtgDefault, &value) && value >= mMinMv && value < kMaxLevelMv) {
        mFullMv = value;
    }
    mHoldMv = std::clamp(mConfig.holdMv / kStepMv * kStepMv, mMinMv, mFullMv);

    if (startThread) mThread = std::thread(&Core::threadMain, this);
}

Core::~Core() {
    Callback abandoned;
    {
        std::lock_guard<std::mutex> lock(mLock);
        mStop = true;
        abandoned.swap(mDone);
        if (mEnd > mClock->nowMs()) writeEnableLocked(0);
    }
    mWake.notifyAll();
    if (mThread.joinable()) mThread.join();
}

int Core::levelFor(int amplitude) const {
    amplitude = std::clamp(amplitude, 1, kFullAmplitude);
    const double part = (amplitude - 1) / double(kFullAmplitude - 1);
    if (mConfig.legacy) return static_cast<int>(std::lround(mMinMv + part * (mFullMv - mMinMv)));
    if (amplitude == kFullAmplitude) return mFullMv;
    // Round down to the register step, as the kernel does.
    const int mv = static_cast<int>(mHoldMv + part * (mFullMv - mHoldMv));
    return std::max(mHoldMv, mv / kStepMv * kStepMv);
}

bool Core::writeLevelLocked(int mv) {
    if (!mHasAmplitude) return true;
    if (mIo->write(kLevel, std::to_string(mv) + "\n")) return true;
    VIB_LOGE("write vtg_level %d failed (%s)", mv, strerror(errno));
    return false;
}

bool Core::writeEnableLocked(int ms) {
    if (mIo->write(kEnable, std::to_string(ms) + "\n")) return true;
    VIB_LOGE("write enable %d failed (%s)", ms, strerror(errno));
    return false;
}

Core::Callback Core::clearTimersLocked() {
    mKickAt = mStepAt = mDoneAt = -1;
    Callback previous;
    previous.swap(mDone);
    mFollow = false;
    return previous;
}

// Level first: the kernel starts the motor from a work item after enable.
bool Core::startPulseLocked(int64_t now, int ms, int amplitude) {
    const bool kick = mConfig.kickMs > 0;
    const bool longPulse = ms > mConfig.kickMs;
    mTarget = amplitude;
    mKickAt = -1;
    // A failed level write must not stop the vibration itself.
    writeLevelLocked(longPulse && !kick ? levelFor(amplitude) : mFullMv);
    if (!writeEnableLocked(ms)) return false;
    mEnd = now + ms;
    if (longPulse && kick) mKickAt = now + mConfig.kickMs;
    return true;
}

Result Core::on(uint32_t timeoutMs, Callback done) {
    std::unique_lock<std::mutex> lock(mLock);
    if (!mUsable) return Result::IO_ERROR;
    const int64_t now = mClock->nowMs();
    const int requested = static_cast<int>(std::min<uint32_t>(timeoutMs, kMaxOnMs));
    int ms = requested;

    if (!mConfig.legacy && ms > 0 && ms < mConfig.minPulseMs) ms = mConfig.minPulseMs;
    const bool stretched = ms != requested;
    const bool completePrevious = mRequestEnd >= 0 && now >= mRequestEnd;
    Callback previous;
    auto finish = [&](Result result) {
        lock.unlock();
        if (result == Result::OK) mWake.notifyAll();
        if (completePrevious && previous) previous();
        return result;
    };

    // A short request while a stretched pulse runs, or right after it, would
    // merge the two into one buzz. Keep the gap and leave this one out.
    if (stretched && mStretchedEnd >= 0 && now < mStretchedEnd + kMinGapMs) {
        previous = clearTimersLocked();
        mRequestEnd = now + requested;
        if (done) {
            mDone = std::move(done);
            mDoneAt = now + requested + kCallbackSlackMs;
        }
        return finish(Result::OK);
    }

    previous = clearTimersLocked();
    mStretchedEnd = -1;

    bool ok = true;
    if (ms == 0) {
        ok = writeEnableLocked(0);
        mEnd = -1;
    } else if (mConfig.legacy) {
        ok = writeEnableLocked(ms);
        if (ok) mEnd = now + ms;
    } else {
        ok = startPulseLocked(now, ms, mAmplitude);
        mFollow = ok && ms > mConfig.kickMs;
        if (ok && stretched) mStretchedEnd = now + ms;
    }
    if (!ok) return finish(Result::IO_ERROR);

    mRequestEnd = now + requested;
    if (done) {
        mDone = std::move(done);
        mDoneAt = now + ms + kCallbackSlackMs;
    }
    return finish(Result::OK);
}

Result Core::off() {
    std::unique_lock<std::mutex> lock(mLock);
    if (!mUsable) return Result::IO_ERROR;
    const int64_t now = mClock->nowMs();

    // An off() after the requested time is the caller's clean-up, not a cancel:
    // let a stretched pulse finish, or it would not be felt. At most
    // minPulseMs longer. The accepted callback is completed either way.
    const bool keepTail = mStretchedEnd >= 0 && now >= mRequestEnd && now < mStretchedEnd;

    Callback completed = clearTimersLocked();
    if (!mConfig.legacy) mAmplitude = kFullAmplitude;
    bool ok = true;
    if (!keepTail) {
        // A cancelled pulse needs no gap; one that already ended still does.
        if (now < mStretchedEnd) mStretchedEnd = -1;
        mEnd = -1;
        ok = writeEnableLocked(0);
    }
    lock.unlock();
    mWake.notifyAll();
    if (completed) completed();
    return ok ? Result::OK : Result::IO_ERROR;
}

Result Core::setAmplitude(int amplitude) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!mHasAmplitude) return Result::UNSUPPORTED;
    if (amplitude < 1 || amplitude > kFullAmplitude) return Result::BAD_VALUE;
    if (mConfig.legacy) {
        return writeLevelLocked(levelFor(amplitude)) ? Result::OK : Result::IO_ERROR;
    }
    mAmplitude = amplitude;
    if (!mFollow || mClock->nowMs() >= mEnd) return Result::OK;
    mTarget = amplitude;
    if (mKickAt >= 0) return Result::OK;  // applied when the kick ends
    return writeLevelLocked(levelFor(amplitude)) ? Result::OK : Result::IO_ERROR;
}

std::vector<Effect> Core::supportedEffects() const {
    if (mConfig.legacy) return {Effect::CLICK};
    std::vector<Effect> effects;
    for (const auto& entry : kEffects) effects.push_back(entry.effect);
    return effects;
}

Result Core::perform(int32_t effect, int32_t strength, uint32_t* totalMs, Callback done) {
    *totalMs = 0;
    const EffectEntry* entry = nullptr;
    for (const auto& candidate : kEffects) {
        if (static_cast<int32_t>(candidate.effect) == effect) entry = &candidate;
    }
    if (entry == nullptr || strength < 0 || strength > 2) return Result::UNSUPPORTED;
    if (mConfig.legacy && entry->effect != Effect::CLICK) return Result::UNSUPPORTED;

    std::unique_lock<std::mutex> lock(mLock);
    if (!mUsable) return Result::IO_ERROR;
    const int64_t now = mClock->nowMs();
    const bool completePrevious = mRequestEnd >= 0 && now >= mRequestEnd;
    Callback previous = clearTimersLocked();
    auto finish = [&](Result result) {
        lock.unlock();
        if (result == Result::OK) mWake.notifyAll();
        if (completePrevious && previous) previous();
        return result;
    };
    mStretchedEnd = -1;

    int total = 0;
    if (mConfig.legacy) {
        static constexpr int kLegacyAmplitude[] = {64, 128, 255};
        total = kLegacyClickMs;
        if (mHasAmplitude && !writeLevelLocked(levelFor(kLegacyAmplitude[strength]))) {
            return finish(Result::IO_ERROR);
        }
        if (!writeEnableLocked(total)) return finish(Result::IO_ERROR);
        mEnd = now + total;
    } else {
        const int ms = std::max(kShortestEffectMs,
                                (entry->ms[strength] * mConfig.effectScalePct + 50) / 100);
        const int amplitude = entry->amplitude[strength];
        mAmplitude = kFullAmplitude;
        if (!startPulseLocked(now, ms, amplitude)) return finish(Result::IO_ERROR);
        total = ms;
        if (entry->repeatGapMs > 0) {
            mStep = {ms, amplitude};
            mStepAt = now + ms + entry->repeatGapMs;
            total += entry->repeatGapMs + ms;
        }
    }

    *totalMs = total;
    mRequestEnd = now + total;
    if (done) {
        mDone = std::move(done);
        mDoneAt = now + total + kCallbackSlackMs;
    }
    return finish(Result::OK);
}

int64_t Core::nextDeadlineLocked() const {
    int64_t next = -1;
    for (int64_t at : {mKickAt, mStepAt, mDoneAt}) {
        if (at >= 0 && (next < 0 || at < next)) next = at;
    }
    return next;
}

Core::Callback Core::runDueLocked(int64_t now) {
    if (mKickAt >= 0 && now >= mKickAt) {
        mKickAt = -1;
        if (now < mEnd && mTarget < kFullAmplitude) writeLevelLocked(levelFor(mTarget));
    }
    if (mStepAt >= 0 && now >= mStepAt) {
        const int64_t late = now - mStepAt;
        mStepAt = -1;
        if (late <= kStaleStepMs && startPulseLocked(now, mStep.ms, mStep.amplitude)) {
            if (mDoneAt >= 0) mDoneAt = std::max(mDoneAt, mEnd + kCallbackSlackMs);
        }
    }
    Callback done;
    // Not before a pending second pulse.
    if (mDoneAt >= 0 && now >= mDoneAt && mStepAt < 0) {
        mDoneAt = -1;
        done.swap(mDone);
    }
    return done;
}

int64_t Core::runDue() {
    Callback done;
    {
        std::lock_guard<std::mutex> lock(mLock);
        done = runDueLocked(mClock->nowMs());
    }
    if (done) done();
    std::lock_guard<std::mutex> lock(mLock);
    return nextDeadlineLocked();
}

// Sleeps until the next deadline or a new request. The monotonic clock stops in
// suspend, so a timer then runs late; the kernel stops the motor by itself.
void Core::threadMain() {
    std::unique_lock<std::mutex> lock(mLock);
    while (!mStop) {
        const int64_t next = nextDeadlineLocked();
        if (next < 0) {
            mWake.wait(lock);
            continue;
        }
        const int64_t now = mClock->nowMs();
        if (now < next) {
            mWake.waitFor(lock, next - now);
            continue;
        }
        Callback done = runDueLocked(now);
        if (done) {
            lock.unlock();
            done();
            done = nullptr;  // release what it holds outside the lock
            lock.lock();
        }
    }
}

}  // namespace vibrator
}  // namespace talkman
