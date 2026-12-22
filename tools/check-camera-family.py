#!/usr/bin/env python3
"""Preflight the selected QCamera2 source and vendor Make declarations (never blobs)."""
import argparse
import hashlib
import re
import sys
from pathlib import Path

# Fail closed on new source contracts; neither the library names alone nor an
# enum sentinel proves ABI compatibility. Source revisions are listed in docs.
HAL = {
    ("b617545feea77d9b2575ce0ece9247c2f0e4721b51c7c09c838c5de58eacf834",
     "f6f8a68690a8025988718502e11d8efb2e96f9177de70ec11fa46f6da87c572b"): "clark",
    ("76b575b00a53876417ac87ec79e357a88be5e01e26bb45eaae493ac4de37ab00",
     "04ede22610a03fd451e5239374841cc7e63a05c92a8a3efda352e0bbb8d1d4e8"): "angler",
}
VENDOR = {
    "f1a25a83d0977856d5577ee3d80e8770bd9df9a0b75c161a5451ac452c044237": "clark",
    # camera-clark/extract/vendor-tree/talkman-camera-xml.mk (clark-vendor.mk)
    "49beffcf1f00170f1a7c6451e722ca55d84bd2311f4696be2b9b356acbda9cbb": "clark",
    "21254e1a8e560052cc3528da47d141332b255a85d895b5029d07983c442c8093": "angler",
}
CORE = {"bin/mm-qcamera-daemon", "lib/libmmcamera2_sensor_modules.so", "lib/liboemcamera.so"}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def hal_family(root):
    hdr = root / "stack/common"
    text = (hdr / "cam_types.h").read_text()
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    m = re.search(r"typedef\s+enum\s*\{([^{}]*)\}\s*cam_intf_parm_type_t\s*;", text)
    if not m:
        raise ValueError("unrecognized metadata enum declaration")
    names = [name.strip() for name in m[1].split(",") if name.strip()]
    # Both baselines use implicit values starting at zero. Never silently
    # misnumber explicitly assigned, conditional, or aliased enumerators.
    if not all(re.fullmatch(r"[A-Za-z_]\w*", name) for name in names):
        raise ValueError("unknown metadata enum syntax")
    key = digest("\n".join(names).encode()), digest((hdr / "cam_intf.h").read_bytes())
    if key not in HAL:
        raise ValueError("unknown or mixed QCamera2 metadata headers; requalify the ARM32 ABI")
    return HAL[key], names.index("CAM_INTF_PARM_MAX"), names.index("CAM_INTF_META_SENSOR_EXPOSURE_TIME")


def vendor_family(paths):
    owners = {}
    seen = set()
    for path in paths:
        if path.suffix != ".mk":
            raise ValueError(f"{path}: expected a vendor makefile, not an installed binary")
        data = path.read_bytes()
        # Inspect the reviewed direct vendor copy declarations only; do not
        # execute make or follow any listed paths to firmware or camera files.
        text = re.sub(r"#[^\n]*", "", data.decode())
        destinations = set(re.findall(r":\$\(TARGET_COPY_OUT_VENDOR\)/([^\s\\:]+)", text))
        provided = CORE & destinations
        if not provided:
            continue
        for dst in sorted(provided):
            if dst in owners:
                raise ValueError(f"duplicate producer for vendor/{dst}: {owners[dst]} and {path}")
            owners[dst] = path
        family = VENDOR.get(digest(data))
        if not family:
            raise ValueError(f"{path}: unreviewed camera vendor declaration; donor unknown")
        seen.add(family)
    if set(owners) != CORE or len(seen) != 1:
        raise ValueError("missing core camera declarations or multiple donor families")
    return seen.pop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qcamera", type=Path,
                        default=Path(__file__).resolve().parents[1] / "camera/QCamera2")
    parser.add_argument("--vendor-mk", type=Path, action="append", required=True,
                        help="selected vendor make fragment, repeat for additional fragments")
    parser.add_argument("--expect", choices=["angler", "clark"])
    args = parser.parse_args()
    try:
        h, maximum, exposure = hal_family(args.qcamera)
        v = vendor_family(args.vendor_mk)
        print(f"QCamera2: {h} (PARM_MAX={maximum}, SENSOR_EXPOSURE_TIME={exposure}); vendor declarations: {v}")
        if h != v:
            raise ValueError(f"{h} QCamera2 cannot be paired with the known {v} vendor declaration")
        if args.expect and h != args.expect:
            raise ValueError(f"requested {args.expect} family, found {h}")
    except (ValueError, OSError) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1
    print("Source-family preflight only; image, ARM32 binary ABI and hardware not tested.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
