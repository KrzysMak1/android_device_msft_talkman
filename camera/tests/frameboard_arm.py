"""Compile workspace code with the local Android 12L toolchain. Outputs only in /tmp."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

top = Path(os.environ["ANDROID_BUILD_TOP"])
device = Path(__file__).resolve().parents[2]
clang = "prebuilts/clang/host/linux-x86/clang-r416183b1/bin/clang"
flags = ["--target=armv7a-linux-androideabi32", "--sysroot=out/soong/ndk/sysroot",
         "-Os", "-Wall", "-Wextra", "-Werror"]

with tempfile.TemporaryDirectory(dir="/tmp") as tmp:
    def compile_source(args, src):
        obj = Path(tmp) / (src.stem + ".o")
        subprocess.run(args + ["-o", obj, src], cwd=top, check=True)
        print(src.name, subprocess.check_output(["file", "-b", obj], text=True).strip(), flush=True)

    for rel in ("sensor_ack/sensor_ack.c", "windows_arc/talkman_icarosd.c",
                "windows_arc/talkman_icaros_dng.c", "windows_lsc/lsc_isp_bridge.c",
                "windows_aec/aec_live.c", "windows_awb/windows_awb_bridge.c"):
        compile_source([clang, *flags, "-c"], device / "camera" / rel)

    # Read just the two target commands. Never invoke Ninja or write under out/.
    targets = {"QCamera3HWI.cpp", "talkman_arc_hal.cpp"}
    with (top / "out/build-lineage_talkman.ninja").open() as rules:
        for line in rules:
            if not line.startswith(" description = target thumb C++: camera.msm8992_32 <= "):
                continue
            name = Path(line.strip()).name
            if name not in targets:
                continue
            cmd = next(s for s in rules if s.startswith(" command = "))
            args = shlex.split(shlex.split(cmd.split(" = ", 1)[1])[2])[1:]
            assert args[0] == clang + "++" and args[-6:-4] == ["-MD", "-MF"]
            args = [s.replace("device/msft/talkman/", str(device) + "/") for s in args[:-6]]
            compile_source(args, device / "camera/QCamera2/HAL3" / name)
            targets.remove(name)
            if not targets:
                break
    assert not targets, targets
