#!/usr/bin/env python3
"""Check the real product and module Make selectors without Android sync or device access."""
from pathlib import Path
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
TAG = '-DTALKMAN_ALS_NOMINAL=1'
Q = '''LOCAL_PATH := .
TARGET_COPY_OUT_SYSTEM := system
include device.mk
my-dir = sensors
CLEAR_VARS := /dev/null
BUILD_SHARED_LIBRARY := {capture}
BUILD_EXECUTABLE := /dev/null
include sensors/Android.mk
all:
\t@echo $(DEVICE_PACKAGE_OVERLAYS)
\t@echo $(als_test_sensor_flags)
'''

def selected(option):
    with tempfile.TemporaryDirectory() as work:
        capture = Path(work) / 'capture.mk'
        capture.write_text('als_test_sensor_flags := $(LOCAL_CFLAGS)\n')
        p = subprocess.run(['make','-s','-f','-',f'TALKMAN_ALS_NOMINAL={option}','all'],
                           cwd=ROOT, input=Q.format(capture=capture), text=True, capture_output=True)
    return p

class Select(unittest.TestCase):
    def test_invalid_refused(self):
        for value in ('yes', 'true false', '1'):
            p = selected(value)
            self.assertNotEqual(p.returncode, 0)
            self.assertIn('TALKMAN_ALS_NOMINAL', p.stderr)

    def test_paired(self):
        for option, nominal in [('', False), ('false', False), ('true', True)]:
            p = selected(option)
            self.assertEqual(p.returncode, 0, p.stderr)
            overlays,flags = p.stdout.splitlines()
            self.assertEqual(TAG in flags.split(), nominal, option)
            by_name = {}
            for directory in overlays.split():
                for path in (ROOT / directory / 'frameworks/base/core/res/res/values').glob('*.xml'):
                    for node in ET.parse(path).getroot():
                        k = node.get('name')
                        if k and (k.startswith('config_autoBrightness') or k in
                             ('config_screenDarkeningThresholds','config_screenBrighteningThresholds')):
                            self.assertNotIn(k, by_name, path)
                            by_name[k] = node
            levels = [int(x.text) for x in by_name['config_autoBrightnessLevels']]
            values = [int(x.text) for x in by_name['config_autoBrightnessLcdBacklightValues']]
            self.assertEqual(len(values), len(levels)+1)
            self.assertEqual(len(by_name['config_autoBrightnessButtonBacklightValues']),len(values))
            if nominal:
                self.assertEqual(levels,[2,3,7,10,13,40,70,100,138,228,250,300,500,946,1000,1176,1384,1781,3000])
                self.assertEqual(values,[13,27,29,41,51,53,76,93,110,116,132,136,139,153,187,191,197,203,216,255])
                self.assertEqual(by_name['config_autoBrightnessBrighteningLightDebounce'].text,'500')
                self.assertEqual(by_name['config_autoBrightnessDarkeningLightDebounce'].text,'8000')
                for k in ('config_screenDarkeningThresholds','config_screenBrighteningThresholds'):
                    self.assertEqual([x.text for x in by_name[k]],['0'])
            else:
                self.assertEqual(levels,[15,40,190,350,600,1000,1600,3000,10000])
                self.assertEqual(values,[10,20,40,55,88,130,167,204,240,255])
                self.assertNotIn('config_autoBrightnessDarkeningLightDebounce',by_name)

if __name__ == '__main__':
    unittest.main()
