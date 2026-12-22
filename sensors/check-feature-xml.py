#!/usr/bin/env python3
"""Check product-selected sensor feature XMLs against the pinned framework; no hardware."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
FRAMEWORK = "2366c0f273df2d37a667e96c1c267d3459bf4568"
HARDWARE = {"accelerometer", "barometer", "compass", "gyroscope", "light", "proximity"}
PREFIX = "android.hardware.sensor."
MAKE = """
LOCAL_PATH := device/msft/talkman
TARGET_BUILD_VARIANT := userdebug
TARGET_COPY_OUT_SYSTEM := system
include $(LOCAL_PATH)/device.mk
report:
	@echo $(sort $(filter frameworks/native/data/etc/android.hardware.sensor.%,$(PRODUCT_COPY_FILES)))
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--frameworks-native", type=Path, required=True,
                        help="public frameworks/native Git checkout containing the pinned R1 commit")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        local = tmp / "device/msft/talkman"
        local.mkdir(parents=True)
        for rel in ("device.mk", "nfc/owner-source.mk"):
            if (ROOT / rel).is_file():
                (local / rel).parent.mkdir(exist_ok=True)
                shutil.copyfile(ROOT / rel, local / rel)
        pairs = subprocess.check_output(["make", "-s", "--no-print-directory", "-f", "-", "report"],
                                        input=MAKE, cwd=tmp, text=True).split()
    features = set()
    for pair in pairs:
        src, dst = pair.split(":")
        expected_dst = "system/etc/permissions/" + Path(src).name
        if dst != expected_dst:
            raise SystemExit(f"Wrong feature destination: {pair}")
        xml = subprocess.check_output(["git", "-C", str(args.frameworks_native), "show",
                                       FRAMEWORK + ":" + src.removeprefix("frameworks/native/")])
        features.update(node.attrib["name"] for node in ET.fromstring(xml).findall("feature"))
    expected = {PREFIX + suffix for suffix in HARDWARE}
    if features != expected:
        raise SystemExit(f"Missing features: {sorted(expected - features)}; "
                         f"unexpected features: {sorted(features - expected)}")
    print("Selected sensor feature XMLs:", ", ".join(sorted(features)))


if __name__ == "__main__":
    main()
