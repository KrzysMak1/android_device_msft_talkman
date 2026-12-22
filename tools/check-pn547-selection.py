#!/usr/bin/env python3
"""Exercise the actual Make selectors in isolation; never use a real input."""
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DEVICE = Path("device/msft/talkman")
MAKE = r"""
LOCAL_PATH := $(DEVICE_ROOT)
my-dir = $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
CLEAR_VARS := /dev/null
BUILD_SHARED_LIBRARY := /dev/null
TARGET_OUT_VENDOR := out/vendor
include $(DEVICE_ROOT)/device.mk
selected := $(filter libpn547_fw,$(PRODUCT_PACKAGES))
include $(DEVICE_ROOT)/nfc/src/Android.mk
.PHONY: report
report:
	@printf '%s\n' '$(selected):$(LOCAL_MODULE):$(LOCAL_SRC_FILES):$(LOCAL_MULTILIB):$(LOCAL_VENDOR_MODULE):$(LOCAL_MODULE_PATH_32):$(LOCAL_MODULE_PATH_64)'
"""
OFF = ":libpn547_fw:libpn547_fw.c:::out/vendor/firmware:out/vendor/firmware"


def main():
    with tempfile.TemporaryDirectory() as tmp:
        temp = Path(tmp)
        # Copy only the public Make recipes into an isolated product tree.
        for rel in ("device.mk", "camera-family.mk", "nfc/owner-source.mk", "nfc/src/Android.mk"):
            dest = temp / DEVICE / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / rel, dest)
        (temp / "Makefile").write_text(MAKE)
        local = temp / DEVICE / "nfc/src/owner-local"
        local.mkdir()
        source = local / "libpn547_fw.c"

        def run(expected=None, error=None):
            # Exercise each state both from the Android root and a device checkout.
            for cwd, root in ((temp, str(DEVICE)), (temp / DEVICE, ".")):
                p = subprocess.run(["make", "-s", "-f", str(temp / "Makefile"),
                                    f"DEVICE_ROOT={root}", "report"], cwd=cwd, text=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                if error is not None:
                    if p.returncode == 0 or error not in p.stderr:
                        raise RuntimeError(f"{root}: expected {error}, got {p.stdout} {p.stderr}")
                elif p.returncode or p.stdout.strip() != expected:
                    raise RuntimeError(f"{root}: unexpected selection: {p.stdout} {p.stderr}")

        run(OFF)
        source.touch()
        run(OFF)  # a source on its own is not consent to package it
        for abi in ("32", "64"):
            marker = local / f"enable-{abi}"
            marker.touch()
            run(f"libpn547_fw:libpn547_fw:owner-local/libpn547_fw.c:{abi}:true:"
                "out/vendor/firmware:out/vendor/firmware")
            marker.unlink()
        (local / "enable-32").touch()
        (local / "enable-64").touch()
        run(error="choose just one")
        (local / "enable-32").unlink()
        source.unlink()
        run(error="requires a local regular source")
        source.mkdir()
        run(error="requires a local regular source")
        source.rmdir()
        source.symlink_to(local / "enable-64")
        run(error="requires a local regular source")
    print("PN547 default, opt-ins and error cases: OK (Make selection only)")


if __name__ == "__main__":
    main()
