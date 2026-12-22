// SPDX-License-Identifier: Apache-2.0
#include "../DesignCapacity.h"

#include <cassert>
#include <cstdio>
#include <fstream>

// This program gets a path in a fresh temporary directory. Never use live sysfs.
int main(int argc, char** argv) {
    assert(argc == 2);
    const char* path = argv[1];
    using talkman::designCapacityUah;
    assert(designCapacityUah(true, 0, path) == 0);  // Missing file.
    assert(designCapacityUah(true, 2900123, path) == 2900123);  // Upstream wins.

    auto checkFile = [&](const char* contents, int expected) {
        { std::ofstream out(path); out << contents; assert(out.good()); }
        assert(designCapacityUah(true, 0, path) == expected);
        assert(designCapacityUah(false, 0, path) == 0);
    };
    checkFile("3043000\n", 3043000);  // Units stay uAh.
    assert(designCapacityUah(true, -10, path) == 3043000);
    assert(designCapacityUah(true, 100000000, path) == 3043000);
    assert(designCapacityUah(true, 2900123, path) == 2900123);
    assert(designCapacityUah(false, 2900123, path) == 0);
    checkFile("3000000\n", 3000000);
    checkFile("2400000", 2400000);
    checkFile("3600000", 3600000);
    checkFile("2399999", 0);
    checkFile("3600001", 0);
    checkFile("3043", 0);  // mAh is not uAh.
    checkFile("-819000", 0);
    checkFile("0", 0);
    checkFile("", 0);
    checkFile("n/a", 0);
    checkFile("3043000x", 0);
    checkFile("3043000 1000", 0);
    checkFile("999999999999999999999999999", 0);
    assert(std::remove(path) == 0);
}
