#include "../Sensors.h"
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace talkman;

int main() {
    char dir[] = "/tmp/talkman-thermal-XXXXXX";
    assert(mkdtemp(dir));
    auto zone = [&](int n, const char* type, const std::string& value) {
        auto path = std::string(dir) + "/thermal_zone" + std::to_string(n);
        std::filesystem::create_directory(path);
        std::ofstream(path + "/type") << type << '\n';
        std::ofstream(path + "/temp") << value << '\n';
    };
    Sensors sensors;
    auto read = [&](const char* name) {
        for (auto& s : sensors.list) if (s.name == std::string(name)) return s;
        std::abort();
    };
    sensors.poll(dir);
    assert(std::isnan(read("CPU0").value));
    zone(3, "tsens_tz_sensor7", "60");
    zone(2, "tsens_tz_sensor12", "115");
    zone(4, "quiet_therm", "37");
    zone(5, "battery", "36500");
    auto board = [&](int t, int level) {
        zone(9, "msm_therm", std::to_string(t));
        sensors.poll(dir);
        assert(read("msm_therm").level == level);
    };
    board(47, 0);
    assert(read("CPU1").value == 60 && read("CPU0").level == 0);
    assert(read("GPU").value == 115 && read("GPU").level == 0);
    assert(read("skin").value == 37 && read("battery").value == 36.5);
    zone(4, "quiet_therm", "-40"); // open thermistor
    sensors.poll(dir);
    assert(std::isnan(read("skin").value) && read("skin").level == 0);
    zone(9, "msm_therm", "48000"); // wrong unit must not look like heat
    sensors.poll(dir);
    assert(std::isnan(read("msm_therm").value) && read("msm_therm").level == 0);
    board(48, 1);
    board(52, 2);
    board(56, 3);
    board(54, 3);
    board(53, 2);
    board(49, 1);
    board(45, 0);
    board(57, 3);
    board(42, 0);
    auto battery = [&](std::string value, int level) {
        zone(5, "battery", value);
        sensors.poll(dir);
        assert(read("battery").level == level);
    };
    for (auto bad : {"", "60000x", "nan", "60.0", "999999999999999999999", "125000",
                     "60000\n0", " 60000", "60000 "}) {
        battery(bad, 0);
        assert(std::isnan(read("battery").value));
    }
    battery("60000", 0);
    battery("59999", 0);
    battery("61000", 0);
    battery("62000", 0);
    battery("63000", 0); // isolated fault while the board is cool
    battery("59999", 0);
    board(48, 1);
    battery("61000", 0);
    battery("62000", 0);
    battery("garbage", 0);
    for (int i = 0; i < 6; i++) battery("62000", 0); // stuck high
    battery("59999", 0);
    battery("60000", 0);
    battery("60100", 0);
    battery("60200", 6);
    battery("59999", 0);
    auto cpu = [&](const char* value, int level) {
        zone(3, "tsens_tz_sensor7", value);
        sensors.poll(dir);
        assert(read("CPU0").level == level);
    };
    cpu("115", 0);
    cpu("116", 0);
    std::filesystem::remove_all(std::string(dir) + "/thermal_zone3");
    sensors.poll(dir);
    assert(std::isnan(read("CPU0").value));
    cpu("115", 0);
    cpu("116", 0);
    cpu("117", 6);
    cpu("114", 0); // never latch shutdown below the limit
    cpu("110", 0);
    cpu("115000", 0);
    assert(std::isnan(read("CPU0").value));
    std::filesystem::remove_all(dir);
    std::cout << "PASS thermal zones, units, invalid input, hysteresis, spikes, stuck and shutdown\n";
}
