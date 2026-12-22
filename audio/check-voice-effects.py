#!/usr/bin/env python3
"""Check the Talkman NS-only capture chain, descriptor and mixer routes."""
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

root = Path(__file__).resolve().parents[1]
voice = root / "voice_processing"
module = "libqcomvoiceprocessingdescriptors"
expected = {
    "ns": "30890b40-4a8d-11e5-b3ee-0002a5d5c51b",
}
ns = {"fx": "http://schemas.android.com/audio/audio_effects_conf/v2_0"}
xml = ET.parse(root / "audio/audio_effects.xml")
errors = []

def require(condition, message):
    if not condition:
        errors.append(message)

libs = xml.findall("fx:libraries/fx:library[@name='qcom_pre_processing']", ns)
require([lib.get("path") for lib in libs] == ["libqcomvoiceprocessing.so"],
        "missing or ambiguous Qualcomm voice processing library")
stream = xml.findall("fx:preprocess/fx:stream[@type='voice_communication']", ns)
require(len(stream) == 1 and [a.get("effect") for a in stream[0].findall("fx:apply", ns)]
        == list(expected), "voice_communication should apply NS alone")
# The speaker echo-reference route is not supported on the selected kernel.
for node in xml.getroot().iter():
    require(node.get("name") != "aec" and node.get("effect") != "aec" and
            node.get("uuid", "").lower() != "d2f1b180-4a8c-11e5-9883-0002a5d5c51b",
            "AEC must not be registered or applied without a verified reference route")

for other in xml.findall("fx:preprocess/fx:stream", ns):
    if other.get("type") != "voice_communication":
        require(not any(a.get("effect") in expected for a in other.findall("fx:apply", ns)),
                "NS should not be automatically applied to other capture sources")
sources = (voice / "voice_processing_descriptors.c").read_text()
for name, uuid in expected.items():
    effects = xml.findall(f"fx:effects/fx:effect[@name='{name}']", ns)
    require([(e.get("library"), e.get("uuid")) for e in effects] ==
            [("qcom_pre_processing", uuid)], f"wrong library or UUID for {name}")
    # Read numeric C initializer data, not comments containing the same UUID.
    data = re.search(rf"\bqcom_product_{name}_descriptor\s*=\s*\{{(.*?)\}};",
                     re.sub(r"//[^\n]*|/\*.*?\*/", "", sources, flags=re.S), re.S)
    values = re.findall(r"0[xX]([0-9a-fA-F]+)", data[1]) if data else []
    # Each descriptor begins with a 10-component type, then its implementation UUID.
    nums = [int(x, 16) for x in values[10:20]]
    actual = (("%08x-%04x-%04x-%04x-" + "%02x" * 6) % tuple(nums)) if len(nums) == 10 else None
    require(actual == uuid, f"descriptor source UUID differs for {name}")
mk = (voice / "Android.mk").read_text()
for variable, value in (("LOCAL_MODULE", module), ("LOCAL_VENDOR_MODULE", "true"),
                        ("LOCAL_MODULE_RELATIVE_PATH", "soundfx")):
    require(bool(re.search(rf"^{variable}\s*:=\s*{value}\s*$", mk, re.M)),
            f"expected {variable} := {value} in the descriptor recipe")
product = (root / "device.mk").read_text().replace("\\\n", " ")
packages = set(token for row in re.findall(r"^PRODUCT_PACKAGES\s*\+=([^\n]*)", product, re.M)
               for token in row.split())
require({module, "libqcomvoiceprocessing", "android.hardware.audio.service"} <= packages,
        "product is missing a required voice-effect package")
# The non-dynamic MSM8992 CAF voice-communication selector can choose any
# of these four NS-only routes depending on the mic and Fluence settings.
mixer = ET.parse(root / "audio/mixer_paths.xml")
def controls(name, active=()):
    nodes = mixer.findall(f"./path[@name='{name}']")
    if len(nodes) != 1 or name in active:
        errors.append(f"missing, ambiguous or cyclic input mixer path: {name}")
        return []
    found = list(nodes[0].findall("ctl"))
    for link in nodes[0].findall("path"):
        found += controls(link.get("name"), (*active, name))
    return found

for path in ("handset-mic", "speaker-mic", "dmic-endfire", "speaker-dmic-endfire"):
    route = controls(path)
    require(any(c.get("name", "").startswith("AIF1_CAP Mixer SLIM TX") and
                c.get("value") == "1" for c in route), f"missing capture mixer for {path}")
    require(not any("REF_EC" in c.get("name", "") for c in route),
            f"unexpected echo-reference dependency in NS-only path {path}")

if errors:
    sys.exit("\n".join(errors))
print("PASS: Talkman voice_communication NS-only, capture routes and vendor soundfx recipe")
