#!/usr/bin/env python3
"""Offline check of the Talkman qcacld receive-antenna product configuration.

Reference: device tree lineage-19.1 f076a41f20280b1245ff5394fb38c4a926066720.
Driver: KrzysMak1/android_kernel_mmo_msm8994 8acdafb525f38e5f7d60f9faf6bdc116049c174f,
drivers/staging/qcacld-2.0/CORE/HDD/{inc/wlan_hdd_cfg.h,src/wlan_hdd_cfg.c}.
This is a source/packaging check, not an RF or device test.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONFIG = "wifi/WCNSS_qcom_cfg.ini"


def main():
    conf = (ROOT / CONFIG).read_text()
    for key, expected in (("gNumRxAnt", "2"), ("gEnable2x2", "1")):
        values = re.findall(r"^\s*" + key + r"\s*=\s*([^#\s]+)", conf, re.M)
        if values != [expected]:
            raise SystemExit(f"{key}: expected one value {expected}, found {values}")

    make = (ROOT / "device.mk").read_text()
    make = "\n".join(line.partition("#")[0] for line in make.splitlines())
    make = make.replace("\\\n", " ")
    entries = []
    for assignment in re.finditer(r"^PRODUCT_COPY_FILES[ \t]*\+=[ \t]*(.*)$", make, re.M):
        entries.extend(assignment.group(1).split())
    for directory in ("$(TARGET_COPY_OUT_SYSTEM)/etc", "$(TARGET_COPY_OUT_VENDOR)"):
        dst = f"{directory}/firmware/wlan/qca_cld/WCNSS_qcom_cfg.ini"
        sources = [entry.partition(":")[0] for entry in entries if entry.partition(":")[2] == dst]
        if sources != [f"$(LOCAL_PATH)/{CONFIG}"]:
            raise SystemExit(f"{dst}: incorrect or duplicate copy rule: {sources}")

    print("Talkman qcacld RX antenna and product copy rules: OK")


if __name__ == "__main__":
    main()
