#!/usr/bin/env python3
"""Check the exact ordinary-product LiveDisplay visibility gate, not hardware."""
import os
import pathlib
import subprocess
import xml.etree.ElementTree as ET

root = pathlib.Path(__file__).resolve().parents[3]
product = (root / "lineage_talkman.mk").read_text()
display = (root / "display/display.mk").read_text()
common = "$(call inherit-product, vendor/lineage/config/common_full_phone.mk)"
assert product.count(common) == 1
# Evaluate the local product overlay declarations before inheriting the ROM
# graph, and the actual optional display package selector. No Android build.
local_product = product.split(common, 1)[0]
fixture = (
    "PRODUCT_PACKAGE_OVERLAYS :=\nPRODUCT_PACKAGES :=\n"
    + local_product
    + "\n" + display
    + "\nall:\n"
    + "\t@printf 'overlays=%s\\npackages=%s\\n' "
    + "'$(PRODUCT_PACKAGE_OVERLAYS)' '$(PRODUCT_PACKAGES)'\n"
)
env = dict(os.environ)
for name in (
    "TALKMAN_LIVEDISPLAY", "TALKMAN_DISPLAY_PATCHES", "TALKMAN_VULKAN_TESTS",
    "MAKEFLAGS", "MFLAGS", "GNUMAKEFLAGS", "MAKEOVERRIDES",
):
    env.pop(name, None)

disabled = "device/msft/talkman/overlay-livedisplay-disabled"
ordinary = "device/msft/talkman/overlay-color"
patched = "device/msft/talkman/display/overlay-patched"
service = "vendor.lineage.livedisplay-service.sysfs"

for requested in (None, "false", "true", "TRUE"):
    for framework_patches in (False, True):
        command = ["make", "--no-print-directory", "-s", "-f", "-"]
        if requested is not None:
            command.append("TALKMAN_LIVEDISPLAY=" + requested)
        if framework_patches:
            command.append("TALKMAN_DISPLAY_PATCHES=true")
        result = subprocess.run(
            command, input=fixture, text=True, capture_output=True, env=env,
        )
        if result.returncode:
            raise RuntimeError(result.stderr.strip() or "isolated Make failed")
        values = dict(line.split("=", 1) for line in result.stdout.splitlines())
        overlays = values["overlays"].split()
        packages = values["packages"].split()
        enabled = requested == "true"
        assert overlays.count(ordinary) == 1
        assert overlays.count(disabled) == (0 if enabled else 1)
        assert packages.count(service) == (1 if enabled else 0)
        assert overlays.count(patched) == int(framework_patches)

resource = ET.parse(
    root / "overlay-livedisplay-disabled/lineage-sdk/lineage/res/res/values/livedisplay.xml"
).getroot()
assert resource.tag == "resources"
assert len(resource) == 1
assert resource[0].tag == "bool"
assert resource[0].attrib == {"name": "config_enableLiveDisplay"}
assert resource[0].text == "false"
print("OK: 8 local Make configurations and exact visibility-only resource")
