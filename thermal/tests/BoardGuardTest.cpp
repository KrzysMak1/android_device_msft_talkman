#include "../BoardGuard.h"

#include <cassert>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <vector>

using talkman::BoardGuard;

// Index of the sample that powers off, -1 for never. -999 = failed read.
static int run(const std::vector<int>& samples, int zone = 0) {
    BoardGuard g(talkman::kCritical[zone]);
    for (size_t i = 0; i < samples.size(); ++i)
        if (g.sample(samples[i] != -999, samples[i])) return static_cast<int>(i);
    return -1;
}

int main() {
    assert(run({50, 53, 55, 56, 56, 56, 56}) == 6);
    assert(run({50, 55, 57, 58, 59, 60}) == 5);
    assert(run(std::vector<int>(1000, 55)) == -1);                // throttling only
    assert(run({40, 40, 90, 40, 40, 90, 40}) == -1);              // single glitches
    assert(run({54, 56, 56, 56, 55, 56, 56, 56, 55}) == -1);      // not in a row
    assert(run({55, 56, 56, 56, -999, 56, 56, 56, 56}) == -1);    // reads failing
    assert(run({55, 56, 56, 56, -999, 56, 56, 56, 56, 56}) == 9);
    assert(run(std::vector<int>(100, -40)) == -1);                // open thermistor
    assert(run(std::vector<int>(100, 125)) == -1);                // shorted sensor
    assert(run({60, 60, 60, 60, 60}) == 4);                       // hot from the start
    // eMMC, 68 C
    assert(run(std::vector<int>(100, 67), 1) == -1);
    assert(run({60, 66, 68, 68, 68, 68}, 1) == 5);
    assert(run({27, 27, 90, 27, 90, 27}, 1) == -1);
    // cpu2 die, 90 C: may jump, still four in a row
    assert(run(std::vector<int>(100, 89), 2) == -1);
    assert(run({40, 91, 92, 91, 90}, 2) == 4);
    assert(run({40, 91, 92, 91, 80, 95, 95, 95, 70}, 2) == -1);
    assert(run({40, 91, 92, 91, -999, 95, 95, 95, 70}, 2) == -1);
    assert(run(std::vector<int>(100, 200), 2) == -1);
    BoardGuard die(talkman::kCritical[2]);
    die.sample(true, 83);
    assert(die.interval() == 5);
    die.sample(true, 84);
    assert(die.interval() == 1);

    BoardGuard g(talkman::kCritical[0]);
    assert(g.interval() == 5);
    g.sample(true, 30);
    assert(g.interval() == 5);
    g.sample(true, 38); g.sample(true, 46); g.sample(true, 50);
    assert(g.interval() == 2);

    char tmp[] = "/tmp/talkman-guard.XXXXXX";
    const std::string root = mkdtemp(tmp);
    for (int i : {0, 16}) {
        const std::string z = root + "/thermal_zone" + std::to_string(i);
        assert(std::system(("mkdir " + z).c_str()) == 0);
        std::ofstream(z + "/type") << (i ? "msm_therm\n" : "other\n");
        std::ofstream(z + "/temp") << (i ? "27\n" : "99\n");
    }
    int c = 0;
    const std::string path = talkman::findZone(root, "msm_therm");
    assert(path == root + "/thermal_zone16/temp");
    assert(talkman::readCelsius(path, &c) && c == 27);
    assert(talkman::findZone(root, "none").empty());
    assert(!talkman::readCelsius(root + "/none", &c));
    std::ofstream(path) << "junk\n";
    assert(!talkman::readCelsius(path, &c));
    assert(std::system(("rm -r " + root).c_str()) == 0);
    std::cout << "PASS 56/68/90 C power-off: confirmed, glitches, bad sensor, zone lookup\n";
}
