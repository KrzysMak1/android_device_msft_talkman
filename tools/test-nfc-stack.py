#!/usr/bin/env python3
"""Evaluate the R1 platform and Talkman Make rules; no APK, firmware or phone is used."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
# LineageOS/android_build@90d006387398ae6899145e6531a304500cfa0f70
BASE_SHA256 = "b06fc13b0948afec30d76a47eeaa12e1762254d50c5a223c86d71e56819ab980"
CHECK = """
LOCAL_PATH := device/msft/talkman
TARGET_COPY_OUT_VENDOR := vendor
TARGET_BUILD_VARIANT := userdebug
include base_system.mk
include $(LOCAL_PATH)/device.mk
.PHONY: report
report:
	@echo $(sort $(filter NfcNci com.android.nfcservices,$(PRODUCT_PACKAGES)))
	@echo $(sort $(filter Tag com.android.nfc_extras,$(PRODUCT_PACKAGES)))
	@echo $(sort $(filter %/libnfc-nci.conf %/libnfc-nxp.conf,$(PRODUCT_COPY_FILES)))
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-system", type=Path, required=True,
                        help="build/make/target/product/base_system.mk from pinned R1")
    args = parser.parse_args()
    base = args.base_system.read_bytes()
    if hashlib.sha256(base).hexdigest() != BASE_SHA256:
        raise SystemExit("Unrecognized base_system.mk; re-review release selection first")
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        local = tmp / "device/msft/talkman"
        local.mkdir(parents=True)
        for path in ("device.mk", "nfc/owner-source.mk"):
            # Earlier target trees do not have the optional PN547 selector.
            if (ROOT / path).is_file():
                (local / path).parent.mkdir(exist_ok=True)
                shutil.copyfile(ROOT / path, local / path)
        (tmp / "base_system.mk").write_bytes(base)
        (tmp / "Makefile").write_text(CHECK)
        expected_copies = [
            f"device/msft/talkman/nfc/{n}:vendor/etc/{n}"
            for n in ("libnfc-nci.conf", "libnfc-nxp.conf")
        ]
        for stack in ("com.android.nfcservices", "NfcNci"):
            data = subprocess.check_output(
                ["make", "--no-print-directory", "-s", f"RELEASE_PACKAGE_NFC_STACK={stack}", "report"],
                cwd=tmp, text=True).splitlines()
            if data != [stack, "Tag com.android.nfc_extras", " ".join(expected_copies)]:
                raise SystemExit(f"{stack}: unexpected product selection: {data}")
            print(f"{stack}: exactly one NFC stack; Tag, extras and vendor configs unchanged")


if __name__ == "__main__":
    main()
