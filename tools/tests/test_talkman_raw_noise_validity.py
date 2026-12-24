#!/usr/bin/env python3
"""Selected HAL3 derived-noise eligibility, not a sensor or HAL execution test."""
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = 'camera-clark' if (ROOT / 'camera-clark/QCamera2/HAL3/QCamera3HWI.cpp').is_file() else 'camera'
SOURCE = ROOT / CAMERA / 'QCamera2/HAL3/QCamera3HWI.cpp'
ORIGINAL_BLOCK = '46c74a8081c8d8270f97c183e30e073f16b5d233839b9cd17c507fd59a9fb2c8'
OLD = '        hasSensitivity = true;'
NEW = '        hasSensitivity = resultIso > 0;'


def block(source):
    start = source.index('    int32_t resultIso = 0;')
    end = source.index('    IF_META_AVAILABLE(uint32_t, cppFrame,', start)
    return source[start:end]


class DerivedNoiseValidity(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = SOURCE.read_text()
        cls.block = block(cls.source)

    def test_only_intended_change_in_calculation(self):
        """All existing real gain/noise/register paths are preserved verbatim."""
        self.assertEqual(self.block.count(NEW), 1)
        self.assertNotIn(OLD, self.block)
        original = self.block.replace(NEW, OLD, 1)
        self.assertEqual(hashlib.sha256(original.encode()).hexdigest(), ORIGINAL_BLOCK)

    def test_backend_iso_still_forwarded_and_new_result_is_local(self):
        update = 'camMetadata.update(ANDROID_SENSOR_SENSITIVITY, sensorSensitivity, 1);'
        self.assertEqual(self.source.count(update), 1)
        self.assertIn(update + '\n        resultIso = *sensorSensitivity;', self.block)
        self.assertIn('    int32_t resultIso = 0;\n    bool hasSensitivity = false;', self.block)
        translate = self.source.index('QCamera3HardwareInterface::translateFromHalMetadata(')
        self.assertIn('    CameraMetadata camMetadata;', self.source[translate:translate + 1000])
        self.assertEqual(self.source.count('camMetadata.update(ANDROID_SENSOR_NOISE_PROFILE,'), 1)

    def test_real_register_path_still_independent(self):
        self.assertIn('const bool tryRegisters = dngWin && property_get_int32(DNG_FRAME_PROP, 0) == 1;', self.block)
        self.assertIn('found = *et > 0 && dng_read_frame(front, driverFrame,', self.block)
        self.assertIn('if (hasSensitivity || found) {', self.block)
        self.assertIn('const bool useWindowsNoise = found || (dngWin && resultIso > 0);', self.block)
        self.assertIn('if (driverFrame && (found || (hasSensitivity && resultIso > 0)) &&', self.block)

    def test_actual_compiled_scalar_predicates(self):
        """Compile actual scalar eligibility expressions; no fake HAL or noise values."""
        assignment, = re.findall(r'^        (hasSensitivity = [^;]+;)$', self.block, re.M)
        eligibility, = re.findall(r'^    if \((hasSensitivity \|\| found)\) \{', self.block, re.M)
        windows, = re.findall(r'^        const bool useWindowsNoise = ([^;]+);$', self.block, re.M)
        yboost, = re.findall(r'^    if \(driverFrame && \((found \|\| \(hasSensitivity && resultIso > 0\))\) &&$', self.block, re.M)
        initialize, = re.findall(r'^    (int32_t resultIso = 0;\n    bool hasSensitivity = false;)$', self.block, re.M)
        source = r'''
#include <cstdint>
#include <cstdio>
#include <climits>
struct Result { bool profile, windows, yboost; };
static Result actual(bool present, int32_t iso, bool dngWin, bool found) {
    INITIALIZE
    if (present) {
        resultIso = iso;
        ASSIGNMENT
    }
    const bool profile = ELIGIBILITY;
    return {profile, profile && (WINDOWS), YBOOST};
}
int main() {
    const int32_t samples[] = {INT32_MIN, -1000, -1, 0, 1, 2, 49, 50, 100, 800, 3200, 51200, INT32_MAX};
    unsigned n = 0, bad = 0;
    for (bool dngWin : {false,true}) for (bool found : {false,true}) {
        if (found && !dngWin) continue;  // producer only tries genuine registers in dngWin mode
        for (bool present : {true,false}) for (int32_t iso : samples) {
            const bool positive = present && iso > 0;
            const Result got = actual(present,iso,dngWin,found);
            ++n;
            if (got.profile != (positive || found) ||
                got.windows != (found || (dngWin && positive)) ||
                got.yboost != (positive || found)) {
                ++bad;
                std::fprintf(stderr,"invalid derived eligibility: present=%d iso=%d dng=%d found=%d\n",present,iso,dngWin,found);
            }
        }
    }
    // Positive -> invalid -> missing -> positive: no inherited previous-frame eligibility.
    const Result before = actual(true,800,false,false);
    const Result invalid = actual(true,0,false,false);
    const Result missing = actual(false,800,false,false);
    const Result later = actual(true,100,false,false);
    ++n;
    if (!before.profile || invalid.profile || missing.profile || !later.profile) ++bad;
    if (bad) { std::fprintf(stderr,"%u/%u eligibility cases failed\n",bad,n); return 1; }
    std::printf("%u actual scalar eligibility cases passed\n",n);
    return 0;
}
'''
        source = source.replace('#include <climits>', '#include <climits>\n#include <initializer_list>')
        for key, value in (('INITIALIZE', initialize), ('ASSIGNMENT', assignment),
                           ('ELIGIBILITY', eligibility), ('WINDOWS', windows), ('YBOOST', yboost)):
            self.assertEqual(source.count(key), 1)
            source = source.replace(key, value)
        with tempfile.TemporaryDirectory(prefix='talkman-noise-validity-') as name:
            cpp = Path(name) / 'predicate.cpp'
            exe = Path(name) / 'predicate'
            cpp.write_text(source)
            subprocess.run(['g++', '-std=c++11', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=undefined', '-fno-sanitize-recover=all', str(cpp), '-o', str(exe)], check=True)
            result = subprocess.run([str(exe)], text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout.strip(), '79 actual scalar eligibility cases passed')
            print(result.stdout.strip())


if __name__ == '__main__':
    unittest.main()
