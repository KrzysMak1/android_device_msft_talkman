#!/usr/bin/env python3
"""Exercise the preflight with real reviewed source trees and makefiles."""
import argparse
import subprocess
import sys
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("clark_qcamera")
parser.add_argument("clark_mk")
parser.add_argument("angler_qcamera")
parser.add_argument("angler_mk")
a = parser.parse_args()
check = [sys.executable, str(Path(__file__).with_name("check-camera-family.py"))]


def case(root, fragments, expect, result, text):
    args = ["--qcamera", root, "--expect", expect]
    for path in fragments:
        args += ["--vendor-mk", path]
    p = subprocess.run(check + args, capture_output=True, text=True)
    if p.returncode != result or text not in p.stdout + p.stderr:
        raise SystemExit(f"Unexpected result ({p.returncode}): {p.stdout}{p.stderr}")


case(a.clark_qcamera, [a.clark_mk], "clark", 0, "PARM_MAX=213, SENSOR_EXPOSURE_TIME=143")
case(a.angler_qcamera, [a.angler_mk], "angler", 0, "PARM_MAX=192, SENSOR_EXPOSURE_TIME=139")
case(a.clark_qcamera, [a.angler_mk], "clark", 1, "clark QCamera2 cannot be paired")
case(a.angler_qcamera, [a.clark_mk], "angler", 1, "angler QCamera2 cannot be paired")
case(a.clark_qcamera, [a.clark_mk, a.angler_mk], "clark", 1, "duplicate producer")
case(a.angler_qcamera, [a.angler_mk], "clark", 1, "requested clark family, found angler")
print("Passed six source-family cases; no binaries opened.")
