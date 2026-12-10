#!/bin/bash
#
# Check proprietary-files.txt dests against PRODUCT_COPY_FILES in
# vendor/msft/talkman/talkman-{vendor,dsp,ois,camera-xml}.mk.
# Does not rewrite those mks (hand-maintained COPY_FILES + comments). They are published in
# extract/vendor-tree/ and installed to vendor/msft/talkman/ by extract/extract-all.sh.
#
# SPDX-License-Identifier: Apache-2.0

set -euo pipefail

MY_DIR="${BASH_SOURCE%/*}"
if [[ ! -d "${MY_DIR}" ]]; then MY_DIR="${PWD}"; fi
MY_DIR="$(cd "${MY_DIR}" && pwd)"

ANDROID_ROOT="$(cd "${MY_DIR}/../../.." && pwd)"
VENDOR_MK_DIR="${ANDROID_ROOT}/vendor/msft/talkman"
if [[ ! -d "${VENDOR_MK_DIR}" ]]; then
  # No vendor tree yet: check the published copy of the makefiles (extract/vendor-tree/).
  VENDOR_MK_DIR="${MY_DIR}/extract/vendor-tree"
fi
LIST="${MY_DIR}/proprietary-files.txt"

if [[ ! -d "${VENDOR_MK_DIR}" ]]; then
  echo "vendor tree missing (tried AOSP vendor/msft/talkman and extract/vendor-tree)" >&2
  exit 1
fi

PYTHON=python3
command -v python3 >/dev/null 2>&1 || PYTHON=python
"${PYTHON}" - "${LIST}" "${VENDOR_MK_DIR}" <<'PY'
import pathlib, re, sys

list_path = pathlib.Path(sys.argv[1])
mk_dir = pathlib.Path(sys.argv[2])

listed = []
for line in list_path.read_text(encoding="utf-8").splitlines():
    line = line.strip()
    if not line or line.startswith("#"):
        continue
    listed.append(line.lstrip("/"))

copy_dests = set()
pat = re.compile(
    r":(?:\$\(TARGET_COPY_OUT_(?:VENDOR|SYSTEM|PRODUCT)\)|system|product)/(\S+)"
)
for mk in sorted(mk_dir.glob("talkman-*.mk")):
    text = mk.read_text(encoding="utf-8")
    for raw in text.splitlines():
        s = raw.strip()
        if s.startswith("#"):
            continue
        for m in re.finditer(
            r":(?:\$\(TARGET_COPY_OUT_VENDOR\)|\$\(TARGET_COPY_OUT_SYSTEM\)|\$\(TARGET_COPY_OUT_PRODUCT\)|system|product)/([^ \\\t]+)",
            s,
        ):
            dest = m.group(0)
            dest = dest.lstrip(":")
            dest = dest.replace("$(TARGET_COPY_OUT_VENDOR)/", "vendor/")
            dest = dest.replace("$(TARGET_COPY_OUT_SYSTEM)/", "system/")
            dest = dest.replace("$(TARGET_COPY_OUT_PRODUCT)/", "product/")
            if dest.startswith("system/"):
                pass
            copy_dests.add(dest.rstrip("\\").strip())

# Exactly nineteen modem payloads are stored in system with runtime vendor
# aliases. Validate the ledger and registration before normalizing paths.
modem_names = (
    "modem.mdt", "modem.b00", "modem.b01", "modem.b03", "modem.b04",
    "modem.b05", "modem.b06", "modem.b07", "modem.b08", "modem.b09",
    "modem.b10", "modem.b11", "modem.b12", "modem.b13", "modem.b14",
    "modem.b18", "modem.b19", "modem.b20", "modem.b22",
)
ledger = (mk_dir / "modem-firmware-files.txt").read_text().splitlines()
if len(ledger) != 19 or len(set(ledger)) != 19 or set(ledger) != set(modem_names):
    sys.exit("modem firmware ledger must contain exactly the nineteen expected basenames")
storage_to_logical = {
    "system/etc/firmware/talkman/" + name: "vendor/firmware/" + name
    for name in modem_names
}
storage_seen = {p for p in copy_dests if p.startswith("system/etc/firmware/talkman/")}
if storage_seen != set(storage_to_logical):
    sys.exit("modem storage COPY_FILES do not match the nineteen-entry symlink ledger")
if set(storage_to_logical.values()) & copy_dests:
    sys.exit("modem runtime aliases must not also be regular vendor COPY_FILES")
android_mk = (mk_dir / "Android.mk").read_text()
registration = " ".join(android_mk.replace("\\\n", " ").split())
required = [
    "TALKMAN_VENDOR_PATH := $(call my-dir)",
    "TALKMAN_MODEM_FIRMWARE_FILES := $(strip $(shell cat $(TALKMAN_VENDOR_PATH)/modem-firmware-files.txt))",
    "$(foreach talkman_modem_name,$(TALKMAN_MODEM_FIRMWARE_FILES), $(call symlink-file,$(TARGET_OUT)/etc/firmware/talkman/$(talkman_modem_name),/system/etc/firmware/talkman/$(talkman_modem_name),$(TARGET_OUT_VENDOR)/firmware/$(talkman_modem_name)))",
    "ALL_DEFAULT_INSTALLED_MODULES += $(addprefix $(TARGET_OUT_VENDOR)/firmware/,$(TALKMAN_MODEM_FIRMWARE_FILES))",
]
if any(needle not in registration for needle in required):
    sys.exit("modem symlink registration or explicit system prerequisites are missing")
copy_dests = {storage_to_logical.get(p, p) for p in copy_dests}
print("modem storage paths / runtime aliases:", len(storage_seen), "/", len(ledger))

# camera/Android.mk builds these ETC modules from device camera/ sources.
# Count their installed destinations without duplicating PRODUCT_COPY_FILES.
copy_dests.update({
    "vendor/etc/camera/msm8992_camera.xml",
    "vendor/etc/camera/mot_imx230_chromatix.xml",
    "system/etc/camera/msm8992_camera.xml",
    "system/etc/camera/mot_imx230_chromatix.xml",
})

listed_set = set(listed)

# Dests installed from a blob that is already listed, under a second name.
# No dump contains these paths, so proprietary-files.txt (a dump manifest that
# extract-files.sh feeds straight to adb pull) must not list them.
derived = {
    # sensor_init_probe() in libmmcamera2_sensor_modules.so only dlopen()s
    # libmmcamera_<name>.so for names in a list compiled into that blob, and
    # "mot_imx230" is not one of them. See talkman-camera-xml.mk.
    "vendor/lib/libmmcamera_imx230.so",
}
missing = sorted(copy_dests - listed_set - derived)
extra = sorted(listed_set - copy_dests)
banned = [p for p in listed if re.search(
    r"imx377|ov5693|nanohub|omadm|activity\.napp|fpctzappfingerprint", p, re.I)]

print("COPY_FILES dests:", len(copy_dests))
print("proprietary-files.txt dests:", len(listed_set))
if missing:
    print("in COPY_FILES, missing from list:")
    for p in missing:
        print(" ", p)
if extra:
    print("in list, not in COPY_FILES:")
    for p in extra:
        print(" ", p)
if banned:
    print("banned dests in list:", banned)
    sys.exit(1)
if missing or extra:
    sys.exit(1)
print("proprietary-files.txt matches talkman COPY_FILES dests")
PY
