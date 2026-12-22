#!/usr/bin/env python3
"""Regression check using actual Clark/Angler declarations, no proprietary inputs."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
from inputs import verify_stage

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("repo", type=Path)
p.add_argument("clark_mk", type=Path)
p.add_argument("angler_mk", type=Path)
a = p.parse_args()
prepare = [sys.executable, str(Path(__file__).with_name("prepare.py")), "--repo", str(a.repo.resolve())]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    subprocess.run(["git", "init", "-q", tmp], check=True)  # exercise enclosing checkout
    for label, files, expected, message in [
        ("wrong", [a.angler_mk], 1, "cannot be paired"),
        ("both", [a.clark_mk, a.angler_mk], 1, "duplicate producer"),
        ("public", [a.clark_mk], 3, "missing owner-generated"),
        ("public", [a.clark_mk], 1, "choose a new output"),
    ]:
        args = prepare + ["--out", str(root/label)]
        for path in files:
            args += ["--vendor-mk", str(path.resolve())]
        r = subprocess.run(args, text=True, capture_output=True)
        if r.returncode != expected or message not in r.stdout + r.stderr:
            raise SystemExit(f"{label}: unexpected result: {r.stdout}{r.stderr}")
    if (root/"wrong").exists() or (root/"both").exists():
        raise SystemExit("family rejection left an output tree")
    staged = root/"public"
    files = [x for x in staged.rglob("*") if x.is_file()]
    if not files or any(x.suffix not in {".c", ".cpp", ".h", ".inc", ".source"} for x in files):
        raise SystemExit("unexpected staged artifacts")
    if list(staged.rglob("Android.mk")) or list(staged.rglob("talkman_yboost_curve.h")):
        raise SystemExit("active build module or synthesized tuning in stage")
    if (staged/"camera/compat").exists():
        raise SystemExit("unqualified legacy compatibility implementation was staged")
    hwi = (staged/"camera/QCamera2/HAL3/QCamera3HWI.cpp").read_text()
    if "open(filePath.c_str()," not in hwi or "open(filePath.string()," in hwi:
        raise SystemExit("the R1 patch was not applied")
    # The donor's literal plus NUL did not fit THREAD_NAME_SIZE (15).
    # Bounded snprintf already made the exact 14 visible bytes used by 24.
    stream = (staged/"camera/QCamera2/stack/mm-camera-interface/src/mm_camera_stream.c").read_text()
    if 'THREAD_NAME_SIZE, "CAM_StrmAppDat")' not in stream or '"CAM_StrmAppData"' in stream:
        raise SystemExit("wrong bounded camera-thread label in compiled source")
    limit = (staged/"camera/QCamera2/stack/mm-camera-interface/inc/mm_camera.h").read_text()
    if "#define THREAD_NAME_SIZE 15" not in limit:
        raise SystemExit("thread label buffer contract changed: requalify")
    verify_stage(staged)
    with (staged/"camera/QCamera2/HAL3/QCamera3HWI.cpp").open("a") as f:
        f.write("// unreviewed local modification\n")
    try:
        verify_stage(staged)
    except ValueError:
        pass
    else:
        raise SystemExit("the compiler input gate accepted a modified stage")
print("Passed four staging cases using only public source and vendor make declarations.")
