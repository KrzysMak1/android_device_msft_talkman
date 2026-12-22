#!/usr/bin/env python3
"""Stage only reviewed, pinned Clark sources outside the active Android build."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
REV = "f076a41f20280b1245ff5394fb38c4a926066720"
Q = "camera/QCamera2"
CODECS = "camera/mm-image-codec"
# Direct and transitive public helpers of the camera HAL. Do not copy entire
# camera helper directories: they can also contain calibration or prebuilts.
HEADERS = """eis/talkman_wineis_observer.h preview_diagnostics.h sensor_ack/dng_frame.h
sensors/imx230_long_exposure/native_modes.h sensors/imx230_long_exposure/native_ready.h
sensors/imx230_long_exposure/native_roi_profile.h sensors/imx230_long_exposure/winmodes_policy.h
windows_aec/front_still.h windows_aec/rear_still.h windows_arc/arc_frame.h
windows_arc/talkman_arc_hal_lsc.h windows_arc/talkman_arc_protocol.h
windows_arc/talkman_arc_win1to1.h windows_arc/talkman_arc_worker_protocol.h windows_arc/talkman_dng_meta.h
windows_awb/talkman_kelvin_range.h windows_color/windows_saturation.h
windows_lsc/front_owner_identity.h windows_lsc/talkman_nvm_check.h""".split()
OBSERVER = """Android.mk sensor_ack.c sensor_ack.h cci_stamp.h register_table.h
native_roi_observer.inc sensor_temperature.h sensor_temperature.inc""".split()
GENERATED = "talkman_yboost_curve.h"


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--repo", type=Path, required=True, help="local device git repo containing " + REV)
    p.add_argument("--vendor-mk", type=Path, required=True, action="append", help="selected Clark vendor make fragment(s)")
    p.add_argument("--out", type=Path, required=True, help="new directory for public sources only")
    p.add_argument("--owner-include", type=Path, help="local directory containing the owner-generated tuning header")
    args = p.parse_args()
    out = args.out.absolute()
    env = dict(os.environ, GIT_NO_LAZY_FETCH="1", GIT_ALLOW_PROTOCOL="file")

    def git(*cmd):
        return subprocess.check_output(["git", "--no-replace-objects", "-C", str(args.repo), *cmd], env=env)

    if out.exists() or out.is_symlink():
        raise ValueError(f"{out}: choose a new output directory")
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        stage = Path(tmp)
        paths = git("ls-tree", "-r", "--name-only", REV, "--", Q, CODECS).decode().splitlines()
        paths = [name for name in paths if Path(name).suffix in {".c", ".cpp", ".h", ".mk"}]
        paths += ["camera/" + name for name in HEADERS]
        paths += ["camera/sensor_ack/" + name for name in OBSERVER]
        for name in paths:
            dest = stage / name
            # Never register duplicate modules, even if placed inside an Android checkout.
            if dest.suffix == ".mk":
                dest = dest.with_suffix(".mk.source")
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(git("cat-file", "blob", f"{REV}:{name}"))
        # Do not let an unrelated enclosing checkout change git apply's prefix.
        subprocess.run(["git", "apply", "--no-index", "--unidiff-zero", str(HERE / "r1-string8.patch")],
                       cwd=stage, env=dict(env, GIT_CEILING_DIRECTORIES=str(stage.parent)), check=True)
        cmd = [sys.executable, str(HERE.parent / "check-camera-family.py"), "--expect", "clark",
               "--qcamera", str(stage / Q)]
        for path in args.vendor_mk:
            cmd += ["--vendor-mk", str(path.resolve())]
        subprocess.run(cmd, check=True)
        out.mkdir()  # refuses a race with any existing output
        (stage / "camera").rename(out / "camera")
    print(f"Staged public source only: {out} (baseline {REV}). No active Android.mk or binaries.", flush=True)
    if not args.owner_include or not (args.owner_include / GENERATED).is_file():
        print(f"BLOCKED: missing owner-generated {GENERATED}. QCamera3Channel cannot compile. "
              "Public sources retained for inspection; no substitute generated.", file=sys.stderr)
        return 3
    print("Owner header present (contents not inspected or copied). Source preparation only.")
    print("PRODUCT LINK NOT READY: libtalkman_camera_compat is required by the legacy vendor daemon; "
          "no supported implementation has been qualified. No replacement is staged.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
