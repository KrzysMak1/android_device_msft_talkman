#!/usr/bin/env python3
"""Check the real pinned platform flag sources, including fail-closed provenance."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
from platform_flags import exact_source, lineage_cp2a

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("android", type=Path)
opts = ap.parse_args()
g, cpp, target, late = lineage_cp2a(opts.android)
for required, flags in (({"-O2", "-D_FORTIFY_SOURCE=3", "-Werror=format-security"}, g),
                        ({"-Wimplicit-fallthrough", "-fvisibility-inlines-hidden"}, cpp),
                        ({"-mcpu=cortex-a53", "-march=armv8-a", "-mthumb", "-Os"}, target),
                        ({"-Werror=fortify-source", "-Werror=null-dereference"}, late)):
    if not required <= set(flags):
        raise SystemExit("missing selected platform compiler flags")
with TemporaryDirectory() as tmp:
    changed = Path(tmp)/"global.go"
    changed.write_text("changed platform configuration\n")
    try:
        exact_source(changed, "dbfd7e8750584e6ba7183f838cbd4ead78ace22de6e6469b391f8b599d8d3d5a")
    except ValueError:
        pass
    else:
        raise SystemExit("changed compiler configuration did not fail closed")
print("Pinned platform globals, ARMv8-A Thumb flags and wrong-source rejection verified.")
