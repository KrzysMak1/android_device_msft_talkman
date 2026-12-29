/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

// Host tests of VibratorCore with fake nodes and a controllable clock.
// Same file in the lineage-19.1 and lineage-24.0 trees. Run: ./run.sh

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
        // The invariant of every test: never above the designed peak.
        if (strcmp(node, "vtg_level") == 0) CHECK(atoi(v.c_str()) <= kMaxLevelMv);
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

// A weak request must still be a voltage that keeps an ERM turning.
void weakAmplitude() {
    Fixture f(gLegacy ? legacyConfig() : Config());
    CHECK(f.core->levelFor(1) >= 1276);
    CHECK(f.core->levelFor(64) >= 1276);
}

void mappingBounds() {
    Fixture f;
    int last = 0;
    for (int a = 1; a <= 255; ++a) {
        const int mv = f.core->levelFor(a);
        CHECK(mv >= 1392 && mv <= 2300);
        CHECK(mv >= last);
        if (a < 255) CHECK_EQ(mv % kStepMv, 0);
        last = mv;
    }
    CHECK_EQ(f.core->levelFor(1), 1392);
    CHECK_EQ(f.core->levelFor(255), 2300);

    // A lower vtg_default is the new ceiling; a higher or broken one is not.
    for (const char* text : {"1856\n", "3596\n", "junk\n", ""}) {
        auto io = std::make_shared<FakeIo>();
        io->nodes["vtg_default"] = text;
        Fixture g(Config(), io);
        CHECK_EQ(g.core->levelFor(255), strcmp(text, "1856\n") == 0 ? 1856 : 2300);
        for (int a = 1; a <= 255; ++a) CHECK(g.core->levelFor(a) <= g.core->levelFor(255));
    }
    Config high;
    high.holdMv = 9999;  // bypasses the property check
    Fixture h(high);
    CHECK_EQ(h.core->levelFor(1), 2300);
}

void kickTiming() {
    Fixture f;
    CHECK(f.core->on(200, f.count()) == Result::OK);
    CHECK(f.core->setAmplitude(1) == Result::OK);
    EXPECT_LOG(f, "vtg_level=2300", "enable=200");
    f.advance(49);
    EXPECT_LOG(f);
    f.advance(1);
    EXPECT_LOG(f, "vtg_level=1392");
    CHECK(f.core->setAmplitude(255) == Result::OK);  // live after the kick
    EXPECT_LOG(f, "vtg_level=2300");
    CHECK_EQ(f.done, 0);
    f.advance(150);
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

void shortPulsesRunAtFullLevel() {
    Fixture f;
    f.core->setAmplitude(1);
    f.core->on(50);
    f.core->setAmplitude(1);
    f.advance(100);
    EXPECT_LOG(f, "vtg_level=2300", "enable=50");

    Config noKick;
    noKick.kickMs = 0;
    Fixture g(noKick);
    g.core->setAmplitude(1);
    g.core->on(100);
    EXPECT_LOG(g, "vtg_level=1392", "enable=100");
}

void cancelEverywhere() {
    for (int at : {0, 1, 49, 50, 51, 199}) {
        Fixture f;
        f.core->setAmplitude(10);
        f.core->on(200, f.count());
        f.advance(at);
        f.take();
        CHECK(f.core->off() == Result::OK);
        CHECK_EQ(f.done, 1);
        EXPECT_LOG(f, "enable=0");
        f.advance(1000);
        EXPECT_LOG(f);  // no late level write
        CHECK_EQ(f.done, 1);
    }
    // Between and during the two halves of a double click.
    for (int at : {10, 70, 149, 150, 170}) {
        Fixture f;
        uint32_t ms = 0;
        f.core->perform(1, 1, &ms, f.count());
        f.advance(at);
        f.take();
        f.core->off();
        CHECK_EQ(f.done, 1);
        EXPECT_LOG(f, "enable=0");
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

void overlappingRequests() {
    Fixture f;
    int first = 0, second = 0;
    f.core->setAmplitude(1);
    f.core->on(400, [&] { ++first; });
    f.advance(20);
    f.core->on(100, [&] { ++second; });
    f.take();
    f.advance(30);  // the first kick would end here
    EXPECT_LOG(f);
    f.advance(20);
    EXPECT_LOG(f, "vtg_level=1392");
    f.advance(500);
    CHECK_EQ(first, 0);
    CHECK_EQ(second, 1);

    // A new effect replaces a double click; its second half is gone.
    uint32_t ms = 0;
    f.core->perform(1, 2, &ms);
    f.advance(10);
    f.core->perform(2, 0, &ms);
    f.take();
    f.advance(1000);
    EXPECT_LOG(f);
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
    EXPECT_LOG(f, "vtg_level=2300", "enable=200");
}

void minimumPulse() {
    Fixture f;
    f.core->on(5, f.count());
    EXPECT_LOG(f, "vtg_level=2300", "enable=40");
    f.advance(40);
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
    g.advance(100);
    g.core->on(10);
    g.advance(4);
    g.take();
    g.core->off();
    EXPECT_LOG(g, "enable=0");
}

// 10 ms on, 20 ms off, as a waveform plays it: distinct pulses, not a buzz.
void shortGapsDoNotMerge() {
    Fixture f;
    std::vector<int> starts;
    // A stop is only allowed once the last pulse had its 40 ms.
    auto record = [&](int t) {
        for (const auto& entry : f.take()) {
            if (entry == "enable=40") starts.push_back(t);
            if (entry == "enable=0") CHECK(t >= starts.back() + 40);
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
    for (size_t i = 1; i < starts.size(); ++i) CHECK(starts[i] - starts[i - 1] >= 40 + kMinGapMs);

    // A long request is never left out.
    Fixture g;
    g.core->on(10);
    g.advance(10);
    g.core->off();
    g.take();
    g.core->on(500);
    EXPECT_LOG(g, "vtg_level=2300", "enable=500");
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
    CHECK_EQ(c.holdMv, 1392);
    CHECK_EQ(c.kickMs, 50);
    CHECK_EQ(c.minPulseMs, 40);
    CHECK_EQ(c.effectScalePct, 100);

    values = {{"ro.vendor.talkman.vib.hold_mv", "1624"},
              {"ro.vendor.talkman.vib.kick_ms", "0"},
              {"ro.vendor.talkman.vib.min_pulse_ms", "100"},
              {"ro.vendor.talkman.vib.effect_scale_pct", "200"},
              {"ro.vendor.talkman.vib.legacy", "true"}};
    c = parseConfig(get);
    CHECK(c.legacy);
    CHECK_EQ(c.holdMv, 1624);
    CHECK_EQ(c.kickMs, 0);
    CHECK_EQ(c.minPulseMs, 100);
    CHECK_EQ(c.effectScalePct, 200);

    for (const char* bad : {"-1", "3596", "2205", "1e3", "abc", " 1500", "1500 ", "99999999999"}) {
        values = {{"ro.vendor.talkman.vib.hold_mv", bad},
                  {"ro.vendor.talkman.vib.kick_ms", "201"},
                  {"ro.vendor.talkman.vib.min_pulse_ms", "101"},
                  {"ro.vendor.talkman.vib.effect_scale_pct", "49"},
                  {"ro.vendor.talkman.vib.legacy", "yes"}};
        c = parseConfig(get);
        CHECK(!c.legacy);
        CHECK_EQ(c.holdMv, 1392);
        CHECK_EQ(c.kickMs, 50);
        CHECK_EQ(c.minPulseMs, 40);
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
            {0, {40, 50, 60}},   {1, {180, 200, 220}}, {2, {30, 35, 40}},  {3, {90, 120, 150}},
            {4, {35, 45, 55}},   {5, {60, 75, 90}},    {21, {25, 30, 35}},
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
    f.take();
    f.core->perform(3, 0, &ms);  // THUD drops to a low level after the kick
    f.core->setAmplitude(255);   // and ignores the waveform amplitude
    f.advance(100);
    EXPECT_LOG(f, "vtg_level=2300", "enable=90", "vtg_level=1508");

    Config scaled;
    scaled.effectScalePct = 50;
    Fixture g(scaled);
    g.core->perform(21, 0, &ms);
    CHECK_EQ(ms, 13);
    g.core->perform(1, 0, &ms);
    CHECK_EQ(ms, 140);  // the pause is not scaled
}

void lateSecondClick() {
    Fixture f;
    uint32_t ms = 0;
    f.core->perform(1, 1, &ms, f.count());
    f.take();
    f.clock->now += 5000;  // as after a suspend
    f.core->runDue();
    EXPECT_LOG(f);
    CHECK_EQ(f.done, 1);
}

void longRequests() {
    for (uint32_t request : {15000u, 15001u, 60000u, 0xffffffffu}) {
        Fixture f;
        CHECK(f.core->on(request, f.count()) == Result::OK);
        EXPECT_LOG(f, "vtg_level=2300", "enable=15000");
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
    CHECK_EQ(io->log.back() == "enable=0", 1);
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

struct Test {
    const char* name;
    void (*run)();
};
#define T(name) {#name, name}
const Test kTests[] = {
        T(weakAmplitude),       T(mappingBounds),        T(kickTiming),
        T(shortPulsesRunAtFullLevel), T(cancelEverywhere), T(cancelledAndExpiredCallbacks),
        T(overlappingRequests),
        T(zeroAndBadAmplitude), T(offResetsAmplitude),   T(minimumPulse),
        T(shortGapsDoNotMerge), T(missingAndReadOnlyNodes), T(properties),
        T(oldBehaviour),        T(effects),              T(lateSecondClick),
        T(longRequests),        T(callbackMayReenter),   T(threaded),
        T(realFiles),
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
