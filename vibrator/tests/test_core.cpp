/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

// Host tests of VibratorCore with fake nodes and a controllable clock.
// The drive tests are those of lineage-19.1, with the AIDL callback completion
// of this tree. Run: ./run.sh

#include "VibratorCore.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <thread>

using namespace talkman::vibrator;

namespace {

int gFailures = 0;
bool gLegacy = false;  // --legacy: run a test against the old 19.1 mapping

#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            ++gFailures;                                                 \
        }                                                                \
    } while (0)
#define CHECK_EQ(a, b)                                                             \
    do {                                                                           \
        const long long va = static_cast<long long>(a), vb = static_cast<long long>(b); \
        if (va != vb) {                                                            \
            fprintf(stderr, "%s:%d: %s = %lld, expected %s = %lld\n", __FILE__,    \
                    __LINE__, #a, va, #b, vb);                                     \
            ++gFailures;                                                           \
        }                                                                          \
    } while (0)

class FakeIo : public NodeIo {
  public:
    std::map<std::string, std::string> nodes{{"enable", "0\n"},
                                             {"vtg_level", "2300\n"},
                                             {"vtg_min", "116\n"},
                                             {"vtg_max", "3596\n"},
                                             {"vtg_default", "2300\n"}};
    std::set<std::string> readOnly;
    std::vector<std::string> log;  // "node=value"
    std::mutex lock;

    bool read(const char* node, std::string* value) override {
        std::lock_guard<std::mutex> guard(lock);
        auto it = nodes.find(node);
        if (it == nodes.end()) return false;
        *value = it->second;
        return true;
    }
    bool write(const char* node, const std::string& value) override {
        std::lock_guard<std::mutex> guard(lock);
        if (!nodes.count(node) || readOnly.count(node)) return false;
        std::string v = value;
        if (!v.empty() && v.back() == '\n') v.pop_back();
        log.push_back(std::string(node) + "=" + v);
        // The invariant of every test: never above the Windows overdrive level.
        if (strcmp(node, "vtg_level") == 0) CHECK(atoi(v.c_str()) <= kOverdriveMv);
        if (strcmp(node, "enable") == 0) CHECK(atoi(v.c_str()) <= kMaxOnMs);
        return true;
    }
    bool writable(const char* node) override {
        std::lock_guard<std::mutex> guard(lock);
        return nodes.count(node) && !readOnly.count(node);
    }
    std::vector<std::string> take() {
        std::lock_guard<std::mutex> guard(lock);
        std::vector<std::string> out;
        out.swap(log);
        return out;
    }
};

class FakeClock : public Clock {
  public:
    std::atomic<int64_t> now{1000};
    int64_t nowMs() override { return now; }
};

using Log = std::vector<std::string>;

struct Fixture {
    std::shared_ptr<FakeIo> io = std::make_shared<FakeIo>();
    std::shared_ptr<FakeClock> clock = std::make_shared<FakeClock>();
    std::unique_ptr<Core> core;
    int done = 0;

    explicit Fixture(Config config = Config(), std::shared_ptr<FakeIo> nodes = nullptr) {
        if (nodes) io = nodes;
        core = std::make_unique<Core>(io, clock, config, false);
        io->take();  // the start-up write, see startupLevel
    }
    Core::Callback count() {
        return [this] { ++done; };
    }
    // Moves the clock, running every timer at its own time.
    void advance(int ms) {
        const int64_t until = clock->now + ms;
        for (;;) {
            const int64_t next = core->runDue();
            if (next < 0 || next > until) break;
            clock->now = std::max<int64_t>(next, clock->now);
        }
        clock->now = until;
        core->runDue();
    }
    Log take() { return io->take(); }
};

Config legacyConfig() {
    Config c;
    c.legacy = true;
    return c;
}

void expectLog(Fixture& f, const Log& want, int line) {
    const Log got = f.take();
    if (got != want) {
        fprintf(stderr, "line %d: log differs:", line);
        for (const auto& s : got) fprintf(stderr, " %s", s.c_str());
        fprintf(stderr, " | expected:");
        for (const auto& s : want) fprintf(stderr, " %s", s.c_str());
        fprintf(stderr, "\n");
        ++gFailures;
    }
}
#define EXPECT_LOG(f, ...) expectLog(f, Log{__VA_ARGS__}, __LINE__)

// Full strength and the start of a pulse as the Windows driver does them. The
// old mapping (--legacy) writes 2300 mV and no overdrive.
void windowsDrive() {
    Fixture f(gLegacy ? legacyConfig() : Config());
    CHECK_EQ(f.core->levelFor(255), 1972);  // code 17
    f.core->perform(0, 1, std::make_unique<uint32_t>().get());
    EXPECT_LOG(f, "vtg_level=3596", "enable=25");
    f.advance(20);
    EXPECT_LOG(f, "vtg_level=1972");
}

void mappingBounds() {
    Fixture f;
    int last = 0;
    for (int a = 1; a <= 255; ++a) {
        const int mv = f.core->levelFor(a);
        CHECK(mv >= kStepMv && mv <= kFullLevelMv);
        CHECK(mv >= last);
        CHECK_EQ(mv % kStepMv, 0);
        last = mv;
    }
    CHECK_EQ(f.core->levelFor(1), 116);
    CHECK_EQ(f.core->levelFor(64), 4 * 116);    // 25 percent
    CHECK_EQ(f.core->levelFor(128), 9 * 116);   // 50 percent
    CHECK_EQ(f.core->levelFor(255), 17 * 116);

    // A lower vtg_default is the new ceiling; a higher or broken one is not.
    for (const char* text : {"1856\n", "3596\n", "junk\n", ""}) {
        auto io = std::make_shared<FakeIo>();
        io->nodes["vtg_default"] = text;
        Fixture g(Config(), io);
        CHECK_EQ(g.core->levelFor(255), strcmp(text, "1856\n") == 0 ? 1856 : 1972);
        for (int a = 1; a <= 255; ++a) CHECK(g.core->levelFor(a) <= g.core->levelFor(255));
    }
}

// The overdrive never goes above vtg_max, and without it there is none.
void overdriveFollowsVtgMax() {
    for (const char* text : {"2320\n", "", "junk\n"}) {
        auto io = std::make_shared<FakeIo>();
        io->nodes["vtg_max"] = text;
        Fixture f(Config(), io);
        f.core->on(200);
        if (strcmp(text, "2320\n") == 0) {
            EXPECT_LOG(f, "vtg_level=2320", "enable=200");
        } else {
            EXPECT_LOG(f, "vtg_level=1972", "enable=200");
        }
    }
}

// The node keeps the last value: a restart during the overdrive must undo it.
void startupLevel() {
    auto io = std::make_shared<FakeIo>();
    Core core(io, std::make_shared<FakeClock>(), Config(), false);
    CHECK(io->take() == Log{"vtg_level=1972"});

}

void kickTiming() {
    Fixture f;
    CHECK(f.core->on(200, f.count()) == Result::OK);
    CHECK(f.core->setAmplitude(1) == Result::OK);
    EXPECT_LOG(f, "vtg_level=3596", "enable=200");
    f.advance(19);
    EXPECT_LOG(f);
    f.advance(1);
    EXPECT_LOG(f, "vtg_level=116");
    CHECK(f.core->setAmplitude(255) == Result::OK);  // live after the kick
    EXPECT_LOG(f, "vtg_level=1972");
    CHECK_EQ(f.done, 0);
    f.advance(180);
    CHECK_EQ(f.done, 0);
    f.advance(kCallbackSlackMs);
    CHECK_EQ(f.done, 1);
    f.advance(1000);
    CHECK_EQ(f.done, 1);
    EXPECT_LOG(f);
    // After the end the node is left alone.
    CHECK(f.core->setAmplitude(1) == Result::OK);
    EXPECT_LOG(f);
}

// Pulses shorter than the kick run on the overdrive; the level goes back after.
void shortPulsesRestoreTheLevel() {
    Fixture f;
    uint32_t ms = 0;
    f.core->perform(2, 1, &ms);
    EXPECT_LOG(f, "vtg_level=3596", "enable=15");
    f.advance(19);
    EXPECT_LOG(f);
    f.advance(1);
    EXPECT_LOG(f, "vtg_level=1972");

    Config noKick;
    noKick.kickMs = 0;
    Fixture g(noKick);
    g.core->setAmplitude(1);
    g.core->on(100);
    EXPECT_LOG(g, "vtg_level=116", "enable=100");
}

// Windows overdrives a start from rest, not a motor that is already running.
void runningMotorGetsNoKick() {
    Fixture f;
    f.core->on(500);
    f.advance(100);
    f.take();
    f.core->on(500);
    EXPECT_LOG(f, "vtg_level=1972", "enable=500");
    f.advance(600);
    f.core->on(500);
    EXPECT_LOG(f, "vtg_level=3596", "enable=500");

    // During the kick a new request does not make it longer.
    Fixture g;
    g.core->on(200);
    g.advance(15);
    g.take();
    g.core->on(200);
    EXPECT_LOG(g, "enable=200");
    g.advance(5);
    EXPECT_LOG(g, "vtg_level=1972");
}

// Whatever the callers do, the overdrive lasts at most the kick time unless the
// motor started from rest again.
void overdriveIsBounded() {
    Config config;
    config.kickMs = kMaxKickMs;
    Fixture f(config);
    int64_t since = -1;
    unsigned seed = 1;
    uint32_t ms = 0;
    for (int t = 0; t < 4000; ++t) {
        seed = seed * 1103515245 + 12345;
        const unsigned pick = (seed >> 16) % 97;
        if (pick == 0) f.core->on((seed >> 8) % 300);
        if (pick == 1) f.core->off();
        if (pick == 2) f.core->setAmplitude(1 + (seed >> 8) % 255);
        if (pick == 3) f.core->perform((seed >> 8) % 6, (seed >> 4) % 3, &ms);
        f.advance(1);
        for (const auto& entry : f.take()) {
            if (entry == "vtg_level=3596") since = f.clock->now;
            else if (entry.rfind("vtg_level=", 0) == 0) since = -1;
        }
        if (since >= 0) CHECK(f.clock->now - since <= kMaxKickMs);
    }
}

// A caller that restarts the motor at once must not keep it on the overdrive.
void quickRestartsGetNoKick() {
    // off() + on(100) every 16 ms, on(25) every 26 ms, TICK every 30 ms.
    const int periods[] = {16, 26, 30};
    for (int pattern = 0; pattern < 3; ++pattern) {
        Fixture f;
        int kicks = 0, overdriveMs = 0;
        bool up = false;
        uint32_t ms = 0;
        auto scan = [&] {
            for (const auto& entry : f.take()) {
                if (entry.rfind("vtg_level=", 0) != 0) continue;
                up = entry == "vtg_level=3596";
                if (up) ++kicks;
            }
        };
        for (int t = 0; t < 960; ++t) {
            if (t % periods[pattern] == 0) {
                if (pattern == 0) {
                    f.core->off();
                    f.core->on(100);
                } else if (pattern == 1) {
                    f.core->on(25);
                } else {
                    f.core->perform(2, 1, &ms);
                }
                scan();
            }
            overdriveMs += up;
            f.advance(1);
            scan();
        }
        CHECK_EQ(kicks, 1);
        CHECK(overdriveMs <= 20);
    }
}

// The overdrive needs 100 ms of standstill, counted from the real stop: the end
// of the pulse or off().
void kickAfterRestOnly() {
    Fixture f;
    f.core->on(500);
    f.advance(50);
    f.core->off();
    f.advance(99);
    f.take();
    f.core->on(200);
    EXPECT_LOG(f, "vtg_level=1972", "enable=200");
    f.core->off();
    f.advance(100);
    f.take();
    f.core->on(200);
    EXPECT_LOG(f, "vtg_level=3596", "enable=200");

    Fixture g;
    g.core->on(200);
    g.advance(299);
    g.take();
    g.core->on(200);
    EXPECT_LOG(g, "vtg_level=1972", "enable=200");
    g.advance(300);
    g.take();
    g.core->on(200);
    EXPECT_LOG(g, "vtg_level=3596", "enable=200");

    // off() on a motor that stopped long ago does not restart the wait.
    Fixture h;
    h.core->on(50);
    h.advance(400);
    h.core->off();
    h.take();
    h.core->on(200);
    EXPECT_LOG(h, "vtg_level=3596", "enable=200");
}

// The old mapping never overdrives, but a previous instance may have left the
// node on 3596 mV.
void legacyStartupLevel() {
    auto io = std::make_shared<FakeIo>();
    io->nodes["vtg_level"] = "3596\n";
    Core core(io, std::make_shared<FakeClock>(), legacyConfig(), false);
    CHECK(io->take() == Log{"vtg_level=2300"});
}

void failedRestoreStopsTheMotor() {
    Fixture f;
    f.core->on(5000);
    f.take();
    f.io->readOnly.insert("vtg_level");
    f.advance(20);
    EXPECT_LOG(f, "enable=0");
}

void destroyedDuringKick() {
    auto io = std::make_shared<FakeIo>();
    {
        Fixture f(Config(), io);
        f.core->on(5000);
        io->take();
    }
    CHECK((io->take() == Log{"enable=0", "vtg_level=1972"}));
}

void cancelEverywhere() {
    for (int at : {0, 1, 19, 20, 21, 199}) {
        Fixture f;
        f.core->setAmplitude(10);
        f.core->on(200, f.count());
        f.advance(at);
        f.take();
        CHECK(f.core->off() == Result::OK);
        CHECK_EQ(f.done, 1);
        if (at < 20) {
            EXPECT_LOG(f, "enable=0", "vtg_level=116");
        } else {
            EXPECT_LOG(f, "enable=0");
        }
        f.advance(1000);
        EXPECT_LOG(f);  // no late level write
        CHECK_EQ(f.done, 1);
    }
    // Between and during the two halves of a double click.
    for (int at : {10, 40, 119, 120, 135}) {
        Fixture f;
        uint32_t ms = 0;
        f.core->perform(1, 1, &ms, f.count());
        f.advance(at);
        f.take();
        f.core->off();
        CHECK_EQ(f.done, 1);
        const Log got = f.take();
        CHECK(!got.empty() && got[0] == "enable=0");
        f.advance(1000);
        EXPECT_LOG(f);
        CHECK_EQ(f.done, 1);
    }
}

void cancelledAndExpiredCallbacks() {
    // Natural completion and off() each consume only one accepted callback.
    Fixture f;
    int first = 0, second = 0;
    CHECK(f.core->on(100, [&] { ++first; }) == Result::OK);
    f.advance(100);  // request expired, callback slack remains
    CHECK_EQ(first, 0);
    CHECK(f.core->on(100, [&] { ++second; }) == Result::OK);
    CHECK_EQ(first, 1);
    CHECK_EQ(second, 0);
    CHECK(f.core->off() == Result::OK);
    CHECK_EQ(second, 1);
    CHECK(f.core->off() == Result::OK);
    f.advance(1000);
    CHECK_EQ(first, 1);
    CHECK_EQ(second, 1);

    // The existing short-pulse gap suppression still performs no new
    // motor write, but both accepted logical requests complete independently.
    Fixture shortPulse;
    CHECK(shortPulse.core->on(5, shortPulse.count()) == Result::OK);
    shortPulse.advance(5);
    shortPulse.take();
    CHECK(shortPulse.core->on(5, shortPulse.count()) == Result::OK);
    CHECK_EQ(shortPulse.done, 1);
    EXPECT_LOG(shortPulse);
    shortPulse.advance(1000);
    CHECK_EQ(shortPulse.done, 2);

    // Replacing an expired request with a failed start still completes only
    // the accepted old callback, never the rejected new one.
    Fixture g;
    uint32_t ms = 0;
    CHECK(g.core->perform(0, 1, &ms, g.count()) == Result::OK);
    g.advance(ms);
    CHECK_EQ(g.done, 0);
    g.io->readOnly.insert("enable");
    CHECK(g.core->on(100, g.count()) == Result::IO_ERROR);
    CHECK_EQ(g.done, 1);
    g.advance(1000);
    CHECK_EQ(g.done, 1);

    Fixture h;
    CHECK(h.core->on(100, h.count()) == Result::OK);
    h.advance(100);
    h.io->readOnly.insert("enable");
    CHECK(h.core->perform(0, 1, &ms, h.count()) == Result::IO_ERROR);
    CHECK_EQ(h.done, 1);
    CHECK_EQ(ms, 0);
    h.advance(1000);
    CHECK_EQ(h.done, 1);

    // Validation that rejects a request before clearing timers leaves the
    // old callback pending for its ordinary natural completion.
    Fixture invalid;
    CHECK(invalid.core->on(100, invalid.count()) == Result::OK);
    invalid.advance(100);
    CHECK(invalid.core->perform(-1, 1, &ms, invalid.count()) == Result::UNSUPPORTED);
    CHECK_EQ(invalid.done, 0);
    invalid.advance(kCallbackSlackMs);
    CHECK_EQ(invalid.done, 1);

    // Failed off() still relinquishes the previously accepted callback;
    // the existing IO_ERROR and hardware behavior are unchanged.
    Fixture j;
    CHECK(j.core->on(100, j.count()) == Result::OK);
    j.io->readOnly.insert("enable");
    CHECK(j.core->off() == Result::IO_ERROR);
    CHECK_EQ(j.done, 1);
    j.advance(1000);
    CHECK_EQ(j.done, 1);

    // An off callback can reenter and start a new request without a lock.
    Fixture k;
    CHECK(k.core->on(100, [&] {
        ++k.done;
        CHECK(k.core->on(100, k.count()) == Result::OK);
    }) == Result::OK);
    CHECK(k.core->off() == Result::OK);
    CHECK_EQ(k.done, 1);
    k.advance(1000);
    CHECK_EQ(k.done, 2);

    // Replacement dispatch happens after installing the new request. An
    // old callback may reenter off() and complete the new callback once.
    Fixture m;
    CHECK(m.core->on(100, [&] {
        ++m.done;
        CHECK(m.core->off() == Result::OK);
    }) == Result::OK);
    m.advance(100);
    CHECK(m.core->perform(0, 1, &ms, m.count()) == Result::OK);
    CHECK_EQ(m.done, 2);
    m.advance(1000);
    CHECK_EQ(m.done, 2);

    // Service shutdown is not an AIDL off(): pending callback is discarded.
    Fixture n;
    CHECK(n.core->on(100, n.count()) == Result::OK);
    n.core.reset();
    CHECK_EQ(n.done, 0);
}

// A callback that off() completes must see the motor stopped and the level back.
void offCallbackSeesRestoredLevel() {
    for (bool safeBrake : {false, true}) {
        Config config;
        config.safeBrake = safeBrake;
        Fixture f(config);
        Log seen;
        CHECK(f.core->on(200, [&] { seen = f.take(); }) == Result::OK);
        f.take();
        f.advance(5);
        CHECK(f.core->off() == Result::OK);
        if (safeBrake) {
            CHECK((seen == Log{"vtg_level=1972", "enable=0"}));
        } else {
            CHECK((seen == Log{"enable=0", "vtg_level=1972"}));
        }
    }
}

// A failed request during the overdrive still restores the level. The callback
// that is still running is dropped, an expired one is completed.
void failedRequestsRestoreTheLevel() {
    for (bool useEffect : {false, true}) {
        Fixture f;
        uint32_t ms = 0;
        CHECK(f.core->on(200, f.count()) == Result::OK);
        f.advance(5);
        f.take();
        f.io->readOnly.insert("enable");
        const Result result = useEffect ? f.core->perform(0, 1, &ms, f.count())
                                        : f.core->on(100, f.count());
        CHECK(result == Result::IO_ERROR);
        EXPECT_LOG(f, "vtg_level=1972");
        CHECK_EQ(f.done, 0);
        f.advance(1000);
        CHECK_EQ(f.done, 0);
    }
    Fixture g;
    CHECK(g.core->on(200, g.count()) == Result::OK);
    g.advance(5);
    g.take();
    g.io->readOnly.insert("enable");
    CHECK(g.core->off() == Result::IO_ERROR);
    EXPECT_LOG(g, "vtg_level=1972");
    CHECK_EQ(g.done, 1);
}

// Dropped and abandoned callbacks are released without the lock: releasing one
// may call back into the core, which would deadlock under the lock.
void callbacksAreReleasedUnlocked() {
    Fixture f;
    Core* core = f.core.get();
    int released = 0;
    auto holder = [&] {
        std::shared_ptr<void> hold(nullptr, [&released, core](void*) {
            core->runDue();
            ++released;
        });
        return Core::Callback([hold] {});
    };
    uint32_t ms = 0;
    CHECK(f.core->on(100, holder()) == Result::OK);
    CHECK(f.core->on(100, holder()) == Result::OK);  // drops the first
    CHECK_EQ(released, 1);
    CHECK(f.core->perform(0, 1, &ms, holder()) == Result::OK);
    CHECK_EQ(released, 2);
    f.core.reset();  // the pending one is discarded
    CHECK_EQ(released, 3);
}

void overlappingRequests() {
    Fixture f;
    int first = 0, second = 0;
    f.core->setAmplitude(1);
    f.core->on(400, [&] { ++first; });
    f.advance(10);
    f.take();
    f.core->on(100, [&] { ++second; });
    EXPECT_LOG(f, "enable=100");
    f.advance(10);
    EXPECT_LOG(f, "vtg_level=116");
    f.advance(500);
    CHECK_EQ(first, 0);
    CHECK_EQ(second, 1);

    // A new effect replaces a double click; its second half is gone.
    uint32_t ms = 0;
    f.core->perform(1, 2, &ms);
    f.advance(25);
    f.core->perform(2, 0, &ms);
    f.take();
    f.advance(1000);
    const Log rest = f.take();
    for (const auto& entry : rest) CHECK(entry.rfind("enable=", 0) != 0);
}

void zeroAndBadAmplitude() {
    Fixture f;
    CHECK(f.core->setAmplitude(0) == Result::BAD_VALUE);
    CHECK(f.core->setAmplitude(256) == Result::BAD_VALUE);
    CHECK(f.core->setAmplitude(-1) == Result::BAD_VALUE);
    EXPECT_LOG(f);
    CHECK(f.core->on(0, f.count()) == Result::OK);
    EXPECT_LOG(f, "enable=0");
    f.advance(kCallbackSlackMs);
    CHECK_EQ(f.done, 1);
}

void offResetsAmplitude() {
    Fixture f;
    f.core->setAmplitude(1);
    f.core->off();
    f.take();
    f.core->on(200);
    f.advance(300);
    EXPECT_LOG(f, "vtg_level=3596", "enable=200", "vtg_level=1972");
}

void minimumPulse() {
    Fixture f;
    f.core->on(5, f.count());
    EXPECT_LOG(f, "vtg_level=3596", "enable=20");
    f.advance(20);
    CHECK_EQ(f.done, 0);
    f.advance(kCallbackSlackMs);
    CHECK_EQ(f.done, 1);

    // The framework's off() after its own 5 ms must not cut the pulse.
    Fixture g;
    g.core->on(5, g.count());
    g.advance(5);
    g.take();
    g.core->off();
    CHECK_EQ(g.done, 1);
    EXPECT_LOG(g);
    g.advance(100);
    CHECK_EQ(g.done, 1);
    // An off() before that is a real cancel.
    g.core->on(5);
    g.advance(200);
    g.core->on(10);
    g.advance(4);
    g.take();
    g.core->off();
    EXPECT_LOG(g, "enable=0", "vtg_level=1972");
}

// 10 ms on, 20 ms off, as a waveform plays it: distinct pulses, not a buzz.
void shortGapsDoNotMerge() {
    Fixture f;
    std::vector<int> starts;
    // A stop is only allowed once the last pulse had its 20 ms.
    auto record = [&](int t) {
        for (const auto& entry : f.take()) {
            if (entry == "enable=20") starts.push_back(t);
            if (entry == "enable=0") CHECK(t >= starts.back() + 20);
        }
    };
    for (int t = 0; t < 300; t += 30) {
        f.core->on(10);
        record(t);
        f.advance(10);
        f.core->off();
        record(t + 10);
        f.advance(20);
    }
    CHECK(starts.size() >= 3);
    for (size_t i = 1; i < starts.size(); ++i) CHECK(starts[i] - starts[i - 1] >= 20 + kMinGapMs);

    // A long request is never left out.
    Fixture g;
    g.core->on(10);
    g.advance(10);
    g.core->off();
    g.take();
    g.core->on(500);
    const Log got = g.take();
    CHECK(!got.empty() && got.back() == "enable=500");
}

void missingAndReadOnlyNodes() {
    auto none = std::make_shared<FakeIo>();
    none->nodes.clear();
    Fixture f(Config(), none);
    uint32_t ms = 7;
    CHECK(!f.core->usable());
    CHECK(!f.core->hasAmplitude());
    CHECK(f.core->on(10) == Result::IO_ERROR);
    CHECK(f.core->off() == Result::IO_ERROR);
    CHECK(f.core->perform(0, 1, &ms) == Result::IO_ERROR);
    CHECK_EQ(ms, 0);

    auto readOnly = std::make_shared<FakeIo>();
    readOnly->readOnly.insert("vtg_level");
    Fixture g(Config(), readOnly);
    CHECK(g.core->usable());
    CHECK(!g.core->hasAmplitude());
    CHECK(g.core->setAmplitude(5) == Result::UNSUPPORTED);
    CHECK(g.core->on(200) == Result::OK);
    g.advance(300);
    EXPECT_LOG(g, "enable=200");

    // Writes that start failing later.
    Fixture h;
    h.io->readOnly.insert("vtg_level");
    CHECK(h.core->on(200) == Result::OK);  // still vibrates
    h.advance(300);
    EXPECT_LOG(h, "enable=200");
    h.io->readOnly.insert("enable");
    CHECK(h.core->on(200, h.count()) == Result::IO_ERROR);
    CHECK(h.core->perform(0, 1, &ms) == Result::IO_ERROR);
    CHECK_EQ(ms, 0);
    h.advance(300);
    CHECK_EQ(h.done, 0);
}

void properties() {
    std::map<std::string, std::string> values;
    auto get = [&](const char* name) { return values[name]; };
    Config c = parseConfig(get);
    CHECK(!c.legacy);
    CHECK(!c.safeBrake);
    CHECK_EQ(c.kickMs, 20);
    CHECK_EQ(c.minPulseMs, 20);
    CHECK_EQ(c.effectScalePct, 100);

    values = {{"ro.vendor.talkman.vib.kick_ms", "0"},
              {"ro.vendor.talkman.vib.min_pulse_ms", "100"},
              {"ro.vendor.talkman.vib.effect_scale_pct", "200"},
              {"ro.vendor.talkman.vib.legacy", "true"},
              {"persist.vendor.vibrator.talkman.safebrake", "1"}};
    c = parseConfig(get);
    CHECK(c.legacy);
    CHECK(c.safeBrake);
    CHECK_EQ(c.kickMs, 0);
    CHECK_EQ(c.minPulseMs, 100);
    CHECK_EQ(c.effectScalePct, 200);

    values = {{"persist.vendor.vibrator.talkman.safebrake", "true"}};
    c = parseConfig(get);
    CHECK(c.safeBrake);

    for (const char* bad : {"-1", "31", "1e3", "abc", " 10", "10 ", "99999999999"}) {
        values = {{"ro.vendor.talkman.vib.kick_ms", bad},
                  {"ro.vendor.talkman.vib.min_pulse_ms", "101"},
                  {"ro.vendor.talkman.vib.effect_scale_pct", "49"},
                  {"ro.vendor.talkman.vib.legacy", "yes"},
                  {"persist.vendor.vibrator.talkman.safebrake", bad}};
        c = parseConfig(get);
        CHECK(!c.legacy);
        CHECK(!c.safeBrake);
        CHECK_EQ(c.kickMs, 20);
        CHECK_EQ(c.minPulseMs, 20);
        CHECK_EQ(c.effectScalePct, 100);
    }
}

void oldBehaviour() {
    Fixture f(legacyConfig());
    f.core->setAmplitude(64);
    EXPECT_LOG(f, "vtg_level=658");  // the value the old HAL wrote
    f.core->on(5);
    f.advance(5);
    f.core->off();
    EXPECT_LOG(f, "enable=5", "enable=0");
    f.core->on(500);
    f.advance(1000);
    EXPECT_LOG(f, "enable=500");
    uint32_t ms = 0;
    CHECK(f.core->perform(0, 0, &ms) == Result::OK);
    CHECK_EQ(ms, 20);
    EXPECT_LOG(f, "vtg_level=658", "enable=20");
    CHECK(f.core->perform(0, 2, &ms) == Result::OK);
    EXPECT_LOG(f, "vtg_level=2300", "enable=20");
    for (int effect : {1, 2, 3, 4, 5, 21}) {
        CHECK(f.core->perform(effect, 1, &ms) == Result::UNSUPPORTED);
        CHECK_EQ(ms, 0);
    }
    CHECK_EQ(f.core->supportedEffects().size(), 1);
}

void effects() {
    Fixture f;
    const std::map<int, std::vector<int>> totals{
            {0, {20, 25, 30}},   {1, {140, 150, 160}}, {2, {10, 15, 20}},  {3, {60, 80, 100}},
            {4, {15, 20, 25}},   {5, {35, 45, 55}},    {21, {10, 12, 15}},
    };
    CHECK_EQ(f.core->supportedEffects().size(), totals.size());
    for (const auto& [effect, want] : totals) {
        for (int strength = 0; strength < 3; ++strength) {
            uint32_t ms = 0;
            const int before = f.done;
            f.take();
            const int64_t start = f.clock->now;
            CHECK(f.core->perform(effect, strength, &ms, f.count()) == Result::OK);
            CHECK_EQ(ms, want[strength]);
            // The motor stops exactly when the reported time is over.
            int64_t stops = 0;
            int pulses = 0;
            for (int t = 0; t <= want[strength] + kCallbackSlackMs; ++t) {
                if (t) f.advance(1);
                for (const auto& entry : f.take()) {
                    if (entry.rfind("enable=", 0) == 0) {
                        stops = f.clock->now - start + atoi(entry.c_str() + 7);
                        ++pulses;
                    }
                }
                CHECK_EQ(f.done - before, t == want[strength] + kCallbackSlackMs ? 1 : 0);
            }
            CHECK_EQ(stops, want[strength]);
            CHECK_EQ(pulses, effect == 1 ? 2 : 1);
        }
    }
    uint32_t ms = 9;
    for (int effect : {-1, 6, 20, 22}) {
        CHECK(f.core->perform(effect, 1, &ms) == Result::UNSUPPORTED);
        CHECK_EQ(ms, 0);
    }
    for (int strength : {-1, 3, 255}) {
        CHECK(f.core->perform(0, strength, &ms) == Result::UNSUPPORTED);
    }
    f.advance(100);
    f.take();
    f.core->perform(3, 0, &ms);  // THUD drops to a low level after the kick
    f.core->setAmplitude(255);   // and ignores the waveform amplitude
    f.advance(100);
    EXPECT_LOG(f, "vtg_level=3596", "enable=60", "vtg_level=1044");

    Config scaled;
    scaled.effectScalePct = 50;
    Fixture g(scaled);
    g.core->perform(21, 0, &ms);
    CHECK_EQ(ms, 10);  // never shorter than 10 ms
    g.core->perform(1, 0, &ms);
    CHECK_EQ(ms, 120);  // the pause is not scaled
}

void lateSecondClick() {
    Fixture f;
    uint32_t ms = 0;
    f.core->perform(1, 1, &ms, f.count());
    f.take();
    f.clock->now += 5000;  // as after a suspend
    f.core->runDue();
    EXPECT_LOG(f, "vtg_level=1972");  // the overdrive ends, no second pulse
    CHECK_EQ(f.done, 1);
}

void longRequests() {
    for (uint32_t request : {15000u, 15001u, 60000u, 0xffffffffu}) {
        Fixture f;
        CHECK(f.core->on(request, f.count()) == Result::OK);
        EXPECT_LOG(f, "vtg_level=3596", "enable=15000");
        f.advance(15000);
        CHECK_EQ(f.done, 0);
        f.advance(kCallbackSlackMs);
        CHECK_EQ(f.done, 1);
    }
}

void callbackMayReenter() {
    Fixture f;
    f.core->on(100, [&] {
        ++f.done;
        f.core->on(100, f.count());
    });
    f.advance(1000);
    CHECK_EQ(f.done, 2);
}

// The real thread and clock: run under TSan too.
void threaded() {
    auto io = std::make_shared<FakeIo>();
    Config config;
    config.kickMs = 2;
    config.minPulseMs = 3;
    std::atomic<int> fired{0};
    {
        Core core(io, std::make_shared<SteadyClock>(), config);
        std::atomic<int> once{0};
        const auto start = std::chrono::steady_clock::now();
        std::atomic<int64_t> elapsedUs{0};
        core.on(20, [&] {
            elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - start)
                                .count();
            ++once;
        });
        for (int i = 0; i < 200 && once == 0; ++i) usleep(5000);
        CHECK(elapsedUs >= 20000);  // never early
        usleep(20000);
        CHECK_EQ(once.load(), 1);

        std::atomic<int> cancelled{0};
        core.on(5000, [&] { ++cancelled; });
        core.off();
        usleep(10000);
        CHECK_EQ(cancelled.load(), 1);

        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&, t] {
                uint32_t ms;
                for (int i = 0; i < 150; ++i) {
                    auto done = std::make_shared<std::atomic<int>>(0);
                    auto callback = [done, &fired] {
                        CHECK_EQ(++*done, 1);
                        ++fired;
                    };
                    switch ((i + t) % 4) {
                        case 0: core.on(1 + i % 7, callback); break;
                        case 1: core.setAmplitude(1 + i); break;
                        case 2: core.perform(i % 6, i % 3, &ms, callback); break;
                        case 3: core.off(); break;
                    }
                    usleep(i % 3 * 700);
                }
            });
        }
        for (auto& thread : threads) thread.join();
        // An expired earlier callback may still be dispatched independently.
        auto finalOnce = std::make_shared<std::atomic<int>>(0);
        core.on(10, [finalOnce] { ++*finalOnce; });
        for (int i = 0; i < 200 && *finalOnce == 0; ++i) usleep(5000);
        CHECK_EQ(finalOnce->load(), 1);
        core.on(5000, [&] { ++cancelled; });  // destroyed while running
    }
    std::string lastEnable;
    for (const auto& entry : io->log) {
        if (entry.rfind("enable=", 0) == 0) lastEnable = entry;
    }
    CHECK(lastEnable == "enable=0");
    CHECK(io->log.back().rfind("vtg_level=3596", 0) != 0);
}

void realFiles() {
    char dir[] = "/tmp/vibcoreXXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    const std::string base = dir;
    auto put = [&](const char* name, const char* text) {
        FILE* f = fopen((base + "/" + name).c_str(), "w");
        CHECK(f != nullptr);
        if (f) {
            fputs(text, f);
            fclose(f);
        }
    };
    SysfsIo io(base);
    std::string value;
    CHECK(!io.writable("enable"));
    CHECK(!io.read("enable", &value));
    CHECK(!io.write("enable", "1\n"));
    put("vtg_default", "2300\n");
    CHECK(io.read("vtg_default", &value));
    CHECK(value == "2300\n");
    put("enable", "");
    CHECK(io.writable("enable"));
    CHECK(io.write("enable", "40\n"));
    CHECK(io.read("enable", &value));
    CHECK(value == "40\n");
    unlink((base + "/enable").c_str());
    unlink((base + "/vtg_default").c_str());
    rmdir(dir);
}

// Simulates qpnp-haptic.c's synchronous VMAX register and asynchronous hrtimer
// stop path so tests can assert the exact VMAX active at every hardware brake
// event and the exact active drive duration at each voltage.
struct BrakeSim {
    struct Brake {
        int64_t at;
        int vmax;
        bool fromTimer;
    };
    struct Segment {
        int64_t ms;
        int vmax;
    };

    int vmax = kFullLevelMv;
    bool running = false;
    int64_t segStart = 0;
    int64_t timerAt = -1;
    std::vector<Brake> brakes;
    std::vector<Segment> segments;

    void advanceTimerTo(int64_t now) {
        if (running && timerAt >= 0 && timerAt <= now) {
            if (timerAt > segStart) segments.push_back({timerAt - segStart, vmax});
            brakes.push_back({timerAt, vmax, true});
            running = false;
            timerAt = -1;
        }
    }

    void apply(const Log& writes, int64_t now) {
        advanceTimerTo(now);
        for (const auto& entry : writes) {
            if (entry.rfind("vtg_level=", 0) == 0) {
                const int nextV = atoi(entry.c_str() + 10);
                if (running && now > segStart) {
                    segments.push_back({now - segStart, vmax});
                    segStart = now;
                }
                vmax = nextV;
            } else if (entry.rfind("enable=", 0) == 0) {
                const int ms = atoi(entry.c_str() + 7);
                if (ms == 0) {
                    if (running) {
                        if (now > segStart) segments.push_back({now - segStart, vmax});
                        brakes.push_back({now, vmax, false});
                        running = false;
                    }
                    timerAt = -1;
                } else {
                    if (!running) segStart = now;
                    running = true;
                    timerAt = now + ms;
                }
            }
        }
    }

    int64_t totalDrivenMs() const {
        int64_t total = 0;
        for (const auto& s : segments) total += s.ms;
        return total;
    }

    int64_t overdriveMs() const {
        int64_t total = 0;
        for (const auto& s : segments) {
            if (s.vmax == kOverdriveMv) total += s.ms;
        }
        return total;
    }

    bool anyOverdriveBrake() const {
        for (const auto& b : brakes) {
            if (b.vmax > kFullLevelMv) return true;
        }
        return false;
    }
};

Config safeBrakeConfig() {
    Config c;
    c.safeBrake = true;
    return c;
}

// Failing case with safeBrake=false: proves the bug exists when the gate is off
// across short pulses, on(0), off(), destructor, and HAL timer jitter.
void safeBrakeOffDemonstratesBug() {
    // 1) Pulse <= 20 ms (TICK MEDIUM = 15 ms): kernel timer brakes at 3596 mV.
    {
        Fixture f;
        BrakeSim sim;
        uint32_t ms = 0;
        f.core->perform(2, 1, &ms);
        sim.apply(f.take(), f.clock->now);
        for (int t = 0; t < 30; ++t) {
            f.advance(1);
            sim.apply(f.take(), f.clock->now);
        }
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kOverdriveMv);
        CHECK(sim.brakes[0].fromTimer);
    }
    // 2) on(0) during overdrive: enable=0 precedes vtg_level=1972.
    {
        Fixture f;
        BrakeSim sim;
        f.core->on(200);
        sim.apply(f.take(), f.clock->now);
        f.advance(5);
        sim.apply(f.take(), f.clock->now);
        f.core->on(0);
        const Log got = f.take();
        sim.apply(got, f.clock->now);
        CHECK((got == Log{"enable=0", "vtg_level=1972"}));
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kOverdriveMv);
    }
    // 3) Destructor during overdrive: enable=0 precedes vtg_level=1972.
    {
        auto io = std::make_shared<FakeIo>();
        auto clock = std::make_shared<FakeClock>();
        BrakeSim sim;
        {
            Core core(io, clock, Config(), false);
            io->take();
            core.on(200);
            sim.apply(io->take(), clock->now);
            clock->now += 5;
        }
        const Log got = io->take();
        sim.apply(got, clock->now);
        CHECK((got == Log{"enable=0", "vtg_level=1972"}));
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kOverdriveMv);
    }
    // 4) 25 ms pulse with 6 ms HAL thread jitter: kernel timer fires at t=25
    // while VMAX is still 3596 mV.
    {
        Fixture f;
        BrakeSim sim;
        uint32_t ms = 0;
        f.core->perform(0, 1, &ms);
        sim.apply(f.take(), f.clock->now);
        f.clock->now += 26;  // HAL thread delayed 6 ms past mKickAt=20
        sim.advanceTimerTo(f.clock->now);
        f.core->runDue();
        sim.apply(f.take(), f.clock->now);
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kOverdriveMv);
        CHECK(sim.brakes[0].fromTimer);
    }
}

// Every supported effect and strength with safeBrake=true: checks exact sysfs
// write sequence, exact felt duration and overdrive duration, and guarantees
// every brake runs at the normal level (never 3596 mV).
void safeBrakeEveryEffect() {
    struct Case {
        int effect;
        int strength;
        int pulseMs;
        int repeatGapMs;
        int normalMv;
    };
    const Case cases[] = {
            {0, 0, 20, 0, 1972},   {0, 1, 25, 0, 1972},    {0, 2, 30, 0, 1972},
            {1, 0, 20, 100, 1972}, {1, 1, 25, 100, 1972},  {1, 2, 30, 100, 1972},
            {2, 0, 10, 0, 1972},   {2, 1, 15, 0, 1972},    {2, 2, 20, 0, 1972},
            {3, 0, 60, 0, 1044},   {3, 1, 80, 0, 1392},    {3, 2, 100, 0, 1624},
            {4, 0, 15, 0, 1972},   {4, 1, 20, 0, 1972},    {4, 2, 25, 0, 1972},
            {5, 0, 35, 0, 1972},   {5, 1, 45, 0, 1972},    {5, 2, 55, 0, 1972},
            {21, 0, 10, 0, 1972},  {21, 1, 12, 0, 1972},   {21, 2, 15, 0, 1972},
    };
    for (const auto& tc : cases) {
        Fixture f(safeBrakeConfig());
        BrakeSim sim;
        uint32_t totalMs = 0;
        CHECK(f.core->perform(tc.effect, tc.strength, &totalMs, f.count()) == Result::OK);
        const int wantTotal = tc.repeatGapMs ? (2 * tc.pulseMs + tc.repeatGapMs) : tc.pulseMs;
        CHECK_EQ(totalMs, wantTotal);

        const int kickDur = std::min(tc.pulseMs, 20);
        const bool guarded = tc.pulseMs < kickDur + kSafeBrakeGuardMs;
        const int firstEnable = guarded ? (kickDur + kSafeBrakeGuardMs) : tc.pulseMs;
        Log allWrites;
        auto step = [&](int ms) {
            for (int i = 0; i < ms; ++i) {
                f.advance(1);
                const Log w = f.take();
                sim.apply(w, f.clock->now);
                allWrites.insert(allWrites.end(), w.begin(), w.end());
            }
        };
        const Log startW = f.take();
        sim.apply(startW, f.clock->now);
        allWrites.insert(allWrites.end(), startW.begin(), startW.end());
        step(wantTotal + kCallbackSlackMs + 10);

        Log want;
        auto appendPulse = [&] {
            want.push_back("vtg_level=3596");
            want.push_back("enable=" + std::to_string(firstEnable));
            want.push_back("vtg_level=" + std::to_string(tc.normalMv));
            if (guarded) {
                const int rem = tc.pulseMs - kickDur;
                want.push_back("enable=" + std::to_string(rem));
            }
        };
        appendPulse();
        if (tc.repeatGapMs) appendPulse();

        CHECK(allWrites == want);
        CHECK(!sim.anyOverdriveBrake());
        const int pulses = tc.repeatGapMs ? 2 : 1;
        CHECK_EQ(sim.brakes.size(), pulses);
        for (const auto& b : sim.brakes) CHECK_EQ(b.vmax, tc.normalMv);
        CHECK_EQ(sim.totalDrivenMs(), pulses * tc.pulseMs);
        CHECK_EQ(sim.overdriveMs(), pulses * kickDur);
        CHECK_EQ(f.done, 1);
    }
}

// 1..40 ms pulses (both unstretched minPulseMs=0 and default minPulseMs=20),
// plus simulated HAL thread jitter (+10 ms): braking must always run at the
// normal level and felt length/strength must match.
void safeBrakePulses1To40() {
    for (int minPulse : {0, 20}) {
        for (int req = 1; req <= 40; ++req) {
            Config cfg = safeBrakeConfig();
            cfg.minPulseMs = minPulse;
            Fixture f(cfg);
            BrakeSim sim;
            const int effectiveMs = std::max(req, minPulse);
            const int kickDur = std::min(effectiveMs, cfg.kickMs);
            CHECK(f.core->on(req, f.count()) == Result::OK);

            Log all = f.take();
            sim.apply(all, f.clock->now);
            for (int t = 0; t < effectiveMs + kSafeBrakeGuardMs + 10; ++t) {
                f.advance(1);
                const Log w = f.take();
                sim.apply(w, f.clock->now);
                all.insert(all.end(), w.begin(), w.end());
            }

            const Log want{
                    "vtg_level=3596",
                    "enable=" + std::to_string(kickDur + kSafeBrakeGuardMs),
                    "vtg_level=1972",
                    "enable=" + std::to_string(effectiveMs - kickDur),
            };
            CHECK(all == want);
            CHECK(!sim.anyOverdriveBrake());
            CHECK_EQ(sim.brakes.size(), 1);
            CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
            CHECK_EQ(sim.totalDrivenMs(), effectiveMs);
            CHECK_EQ(sim.overdriveMs(), kickDur);
            CHECK_EQ(f.done, 1);
        }
    }

    // HAL thread jitter (+10 ms past mKickAt) on 1..40 ms pulses: kernel timer
    // still has >= 40 ms left, so VMAX drops before stop and never brakes at 3596 mV.
    for (int req : {1, 10, 15, 20, 21, 25, 30, 40}) {
        Config cfg = safeBrakeConfig();
        cfg.minPulseMs = 0;
        Fixture f(cfg);
        BrakeSim sim;
        f.core->on(req);
        sim.apply(f.take(), f.clock->now);
        const int kickDur = std::min(req, cfg.kickMs);
        f.clock->now += kickDur + 10;
        sim.advanceTimerTo(f.clock->now);
        f.core->runDue();
        sim.apply(f.take(), f.clock->now);
        f.clock->now += 100;
        sim.advanceTimerTo(f.clock->now);
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
    }
}

// off() and on(0) during overdrive always write vtg_level=<normal> before enable=0.
void safeBrakeOffAndOnZeroDuringOverdrive() {
    for (bool useOnZero : {false, true}) {
        for (int at : {0, 1, 10, 19, 20, 21}) {
            Fixture f(safeBrakeConfig());
            BrakeSim sim;
            f.core->setAmplitude(10);  // levelFor(10) = 116 mV
            f.core->on(200, f.count());
            sim.apply(f.take(), f.clock->now);
            for (int t = 0; t < at; ++t) {
                f.advance(1);
                sim.apply(f.take(), f.clock->now);
            }
            CHECK((useOnZero ? f.core->on(0) : f.core->off()) == Result::OK);
            const Log stopW = f.take();
            sim.apply(stopW, f.clock->now);
            if (at < 20) {
                CHECK((stopW == Log{"vtg_level=116", "enable=0"}));
            } else {
                CHECK((stopW == Log{"enable=0"}));
            }
            CHECK(!sim.anyOverdriveBrake());
            CHECK_EQ(sim.brakes.size(), 1);
            CHECK_EQ(sim.brakes[0].vmax, 116);
            f.advance(200);
            EXPECT_LOG(f);
        }
    }

    // Stretched pulse on(5): off() at t=4 cancels safely; off() at t=5 keeps tail
    // and stops safely at t=20.
    {
        Fixture f(safeBrakeConfig());
        BrakeSim sim;
        f.core->on(5);
        sim.apply(f.take(), f.clock->now);
        f.advance(4);
        f.core->off();
        const Log w = f.take();
        sim.apply(w, f.clock->now);
        CHECK((w == Log{"vtg_level=1972", "enable=0"}));
        CHECK(!sim.anyOverdriveBrake());
    }
    {
        Fixture f(safeBrakeConfig());
        BrakeSim sim;
        f.core->on(5);
        sim.apply(f.take(), f.clock->now);
        f.advance(5);
        f.core->off();
        EXPECT_LOG(f);  // keepTail
        for (int t = 0; t < 20; ++t) {
            f.advance(1);
            sim.apply(f.take(), f.clock->now);
        }
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
        CHECK_EQ(sim.totalDrivenMs(), 20);
    }
}

// Re-trigger during overdrive: short over long, long over short, and re-trigger
// right at expiry before runDue() ran.
void safeBrakeRetrigger() {
    // 1) on(200) re-triggered at t=10 with TICK LIGHT (10 ms, ends at t=20).
    {
        Fixture f(safeBrakeConfig());
        BrakeSim sim;
        uint32_t ms = 0;
        f.core->on(200);
        sim.apply(f.take(), f.clock->now);
        f.advance(10);
        sim.apply(f.take(), f.clock->now);
        f.core->perform(2, 0, &ms);
        const Log reW = f.take();
        sim.apply(reW, f.clock->now);
        CHECK((reW == Log{"enable=60"}));  // guarded until t=70
        for (int t = 0; t < 20; ++t) {
            f.advance(1);
            sim.apply(f.take(), f.clock->now);
        }
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
        CHECK_EQ(sim.totalDrivenMs(), 20);
    }
    // 2) on(200) re-triggered at t=10 with on(5) (minPulseMs=0, ends at t=15 < 20).
    {
        Config cfg = safeBrakeConfig();
        cfg.minPulseMs = 0;
        Fixture f(cfg);
        BrakeSim sim;
        f.core->on(200);
        sim.apply(f.take(), f.clock->now);
        f.advance(10);
        f.core->on(5);
        const Log reW = f.take();
        sim.apply(reW, f.clock->now);
        CHECK((reW == Log{"enable=55"}));  // mKickAt clamped to t=15, guard t=65
        for (int t = 0; t < 20; ++t) {
            f.advance(1);
            sim.apply(f.take(), f.clock->now);
        }
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
        CHECK_EQ(sim.totalDrivenMs(), 15);
    }
    // 3) TICK LIGHT (10 ms) re-triggered at t=5 with on(30) (ends at t=35).
    {
        Fixture f(safeBrakeConfig());
        BrakeSim sim;
        uint32_t ms = 0;
        f.core->perform(2, 0, &ms);
        sim.apply(f.take(), f.clock->now);
        f.advance(5);
        f.core->on(30);
        const Log reW = f.take();
        sim.apply(reW, f.clock->now);
        CHECK((reW == Log{"enable=55"}));  // mKickAt stays t=10, guard t=60
        for (int t = 0; t < 40; ++t) {
            f.advance(1);
            sim.apply(f.take(), f.clock->now);
        }
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
        CHECK_EQ(sim.totalDrivenMs(), 35);
    }
    // 4) TICK MEDIUM (15 ms) re-triggered at t=15 BEFORE runDue() ran.
    {
        Fixture f(safeBrakeConfig());
        BrakeSim sim;
        uint32_t ms = 0;
        f.core->perform(2, 1, &ms);
        sim.apply(f.take(), f.clock->now);
        f.clock->now += 15;  // skip runDue()
        f.core->on(25);
        const Log reW = f.take();
        sim.apply(reW, f.clock->now);
        CHECK((reW == Log{"vtg_level=1972", "enable=25"}));
        for (int t = 0; t < 40; ++t) {
            f.advance(1);
            sim.apply(f.take(), f.clock->now);
        }
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
    }
}

// Destructor during overdrive (both mid-pulse and past mEnd with kernel guard
// still active) always lowers VMAX before enable=0.
void safeBrakeDestructor() {
    // 1) Destroyed mid-pulse during overdrive.
    {
        auto io = std::make_shared<FakeIo>();
        auto clock = std::make_shared<FakeClock>();
        BrakeSim sim;
        {
            Core core(io, clock, safeBrakeConfig(), false);
            io->take();
            core.on(200);
            sim.apply(io->take(), clock->now);
            clock->now += 5;
        }
        const Log got = io->take();
        sim.apply(got, clock->now);
        CHECK((got == Log{"vtg_level=1972", "enable=0"}));
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
    }
    // 2) Destroyed past mEnd before runDue() ran on a guarded short pulse.
    {
        auto io = std::make_shared<FakeIo>();
        auto clock = std::make_shared<FakeClock>();
        BrakeSim sim;
        {
            Core core(io, clock, safeBrakeConfig(), false);
            io->take();
            uint32_t ms = 0;
            core.perform(2, 1, &ms);  // 15 ms, guarded with enable=65
            sim.apply(io->take(), clock->now);
            clock->now += 20;  // past mEnd=15, before guard=65, runDue not called
        }
        const Log got = io->take();
        sim.apply(got, clock->now);
        CHECK((got == Log{"vtg_level=1972", "enable=0"}));
        CHECK(!sim.anyOverdriveBrake());
        CHECK_EQ(sim.brakes.size(), 1);
        CHECK_EQ(sim.brakes[0].vmax, kFullLevelMv);
    }
}

// Threaded TSan check with safeBrake=true.
void safeBrakeThreaded() {
    auto io = std::make_shared<FakeIo>();
    Config config = safeBrakeConfig();
    config.kickMs = 2;
    config.minPulseMs = 3;
    {
        Core core(io, std::make_shared<SteadyClock>(), config);
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&, t] {
                uint32_t ms;
                for (int i = 0; i < 100; ++i) {
                    switch ((i + t) % 5) {
                        case 0: core.on(i % 7); break;
                        case 1: core.setAmplitude(1 + (i % 255)); break;
                        case 2: core.perform(i % 6, i % 3, &ms); break;
                        case 3: core.off(); break;
                        case 4: core.on(0); break;
                    }
                    usleep((i % 3) * 500);
                }
            });
        }
        for (auto& thread : threads) thread.join();
        core.on(5000);  // destroyed while running in overdrive
    }
    // Verify that in the full write log, enable=0 NEVER occurs while the last
    // written vtg_level was overdrive (3596 mV).
    int curVmax = kFullLevelMv;
    for (const auto& entry : io->log) {
        if (entry.rfind("vtg_level=", 0) == 0) {
            curVmax = atoi(entry.c_str() + 10);
        } else if (entry == "enable=0") {
            CHECK(curVmax <= kFullLevelMv);
        }
    }
}

struct Test {
    const char* name;
    void (*run)();
};
#define T(name) {#name, name}
const Test kTests[] = {
        T(windowsDrive),        T(mappingBounds),        T(kickTiming),
        T(overdriveFollowsVtgMax), T(startupLevel),      T(runningMotorGetsNoKick),
        T(overdriveIsBounded),  T(failedRestoreStopsTheMotor), T(destroyedDuringKick),
        T(shortPulsesRestoreTheLevel), T(cancelEverywhere), T(overlappingRequests),
        T(cancelledAndExpiredCallbacks), T(offCallbackSeesRestoredLevel),
        T(failedRequestsRestoreTheLevel), T(callbacksAreReleasedUnlocked),
        T(zeroAndBadAmplitude), T(offResetsAmplitude),   T(minimumPulse),
        T(shortGapsDoNotMerge), T(missingAndReadOnlyNodes), T(properties),
        T(oldBehaviour),        T(effects),              T(lateSecondClick),
        T(longRequests),        T(callbackMayReenter),   T(threaded),
        T(realFiles),             T(quickRestartsGetNoKick), T(kickAfterRestOnly),
        T(legacyStartupLevel),    T(safeBrakeOffDemonstratesBug), T(safeBrakeEveryEffect),
        T(safeBrakePulses1To40),  T(safeBrakeOffAndOnZeroDuringOverdrive),
        T(safeBrakeRetrigger),    T(safeBrakeDestructor),    T(safeBrakeThreaded),
};

}  // namespace

int main(int argc, char** argv) {
    const char* only = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--legacy") == 0) {
            gLegacy = true;
        } else {
            only = argv[i];
        }
    }
    int ran = 0;
    for (const auto& test : kTests) {
        if (only && strcmp(only, test.name) != 0) continue;
        const int before = gFailures;
        test.run();
        ++ran;
        if (gFailures != before) fprintf(stderr, "FAIL %s\n", test.name);
    }
    printf("%d tests, %d failed checks\n", ran, gFailures);
    return gFailures || !ran ? 1 : 0;
}
