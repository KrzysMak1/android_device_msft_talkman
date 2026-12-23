#!/usr/bin/env python3
"""Check the Talkman input and backlight settings selected by device.mk (host only)."""
from pathlib import Path
import subprocess
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
# Evaluate the local product makefile without inheriting the full Android tree.
# Report the real copy-file source and overlay path, not assumed source paths.
MANIFEST_QUERY = """\
LOCAL_PATH := .
TARGET_COPY_OUT_SYSTEM := system
include device.mk
.PHONY: locations
locations:
	@echo $(filter %:system/usr/idc/synaptics_rmi4_i2c.idc,$(PRODUCT_COPY_FILES))
	@echo $(DEVICE_PACKAGE_OVERLAYS)
"""


class TalkmanPanel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        rows = subprocess.check_output(
            ["make", "--no-print-directory", "-s", "-f", "-", "TALKMAN_ALS_NOMINAL=false", "locations"],
            cwd=ROOT, input=MANIFEST_QUERY, text=True,
        ).splitlines()
        idc, = rows[0].split()
        cls.idc = ROOT / idc.split(":")[0]
        cls.resources = ET.Element("resources")
        for overlay in rows[1].split():
            values = ROOT / overlay / "frameworks/base/core/res/res/values"
            for filename in ("config.xml", "talkman_als.xml"):
                if (values / filename).is_file():
                    cls.resources.extend(ET.parse(values / filename).getroot())

    def test_synaptics_contact_geometry(self):
        props = {}
        for line in self.idc.read_text().splitlines():
            if line.strip() and not line.lstrip().startswith("#"):
                key, value = (part.strip() for part in line.split("=", 1))
                self.assertNotIn(key, props)
                props[key] = value
        self.assertEqual(props["touch.deviceType"], "touchScreen")
        self.assertEqual(props["touch.size.calibration"], "diameter")
        self.assertEqual(float(props["touch.size.scale"]), 10)
        self.assertEqual(float(props["touch.size.bias"]), 0)
        self.assertEqual(float(props["touch.pressure.scale"]), 0.0125)

    def test_talkman_brightness_curve(self):
        def array(name):
            matches = self.resources.findall(f"./integer-array[@name='{name}']")
            self.assertEqual(len(matches), 1)
            return [int(item.text) for item in matches[0].findall("item")]

        levels = array("config_autoBrightnessLevels")
        values = array("config_autoBrightnessLcdBacklightValues")
        self.assertEqual(len(values), len(levels) + 1)  # Android prepends zero lux.
        self.assertTrue(all(i < j for i, j in zip([0] + levels, levels)))
        self.assertTrue(all(0 <= v <= 255 for v in values))
        self.assertEqual(values, sorted(values))
        # Working lineage-19.1 panel response, not Cityman's lux-to-nits table.
        self.assertEqual(levels, [15, 40, 190, 350, 600, 1000, 1600, 3000, 10000])
        self.assertEqual(values, [10, 20, 40, 55, 88, 130, 167, 204, 240, 255])


if __name__ == "__main__":
    unittest.main()
