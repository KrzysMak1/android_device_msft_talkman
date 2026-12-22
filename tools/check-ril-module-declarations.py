#!/usr/bin/env python3
"""Check the documented producer of Talkman's four Cityman RIL packages.

Run explicitly from the Android source root (or pass the root as an argument).
Only the public Android.mk is read as text; nothing in it is executed. The
check covers the donor's literal Make declarations, not other source paths,
conditional configurations, dependency resolution, compilation, or hardware.
"""

import argparse
from pathlib import Path
import re
import sys

RECIPE = Path("kernel/mmo/msm8994/tools/cityman-ril/Android.mk")
REFERENCE = ("https://github.com/giannoccarol/android_kernel_mmo_msm8994/blob/"
             "a3430f80e11f41798b5431f201d0c4d0389adfe1/tools/cityman-ril/Android.mk")
EXPECTED = {
    "libcityman_ds_target": "BUILD_SHARED_LIBRARY",
    "libcityman_ril_init": "BUILD_SHARED_LIBRARY",
    "cityman-uim-bootstrap": "BUILD_EXECUTABLE",
    "cityman-ims-profile": "BUILD_EXECUTABLE",
}


def declarations(recipe):
    found = {name: [] for name in EXPECTED}
    active = False
    name = None
    for raw in recipe.replace("\\\n", " ").splitlines():
        line = raw.partition("#")[0].strip()
        if re.match(r"(?:ifeq|ifneq|ifdef|ifndef|define)(?:\s|\(|$)", line):
            raise ValueError("conditional or generated Make declarations require manual review")
        if re.fullmatch(r"include\s+\$\(CLEAR_VARS\)", line):
            active, name = True, None
            continue
        assignment = re.fullmatch(r"LOCAL_MODULE\s*:?=\s*(\S+)", line)
        if active and assignment:
            name = assignment[1]
        build = re.fullmatch(r"include\s+\$\((BUILD_\w+)\)", line)
        if build:
            if active and name in found:
                found[name].append(build[1])
            active, name = False, None
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("android_root", type=Path, nargs="?", default=Path.cwd(),
                        help="Android source root (default: current directory)")
    args = parser.parse_args()
    try:
        found = declarations((args.android_root / RECIPE).read_text(encoding="utf-8"))
    except (OSError, ValueError) as err:
        print(f"Cannot verify {RECIPE}: {err}", file=sys.stderr)
        print("Expected: " + ", ".join(EXPECTED), file=sys.stderr)
        print("Reference declaration: " + REFERENCE, file=sys.stderr)
        return 1
    errors = []
    for name, kind in EXPECTED.items():
        if not found[name]:
            errors.append(f"missing: {name} (expected {kind})")
        elif found[name] != [kind]:
            errors.append(f"{name}: expected one {kind}, found {', '.join(found[name])}")
    if errors:
        print(f"Unverified declarations at {RECIPE}:\n" + "\n".join(errors), file=sys.stderr)
        print("Reference declaration: " + REFERENCE, file=sys.stderr)
        return 1
    print(f"4 declarations at {RECIPE}: " + ", ".join(EXPECTED))
    return 0


if __name__ == "__main__":
    sys.exit(main())
