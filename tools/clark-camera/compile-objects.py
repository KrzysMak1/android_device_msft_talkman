#!/usr/bin/env python3
"""Compile all declared Clark HAL/stack TUs separately; no shared library is linked."""
import argparse
import hashlib
import os
import re
from pathlib import Path
import subprocess
import sys
from inputs import owner_include, source_list, verify_stage
from platform_flags import lineage_cp2a

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--stage", required=True, type=Path)
parser.add_argument("--android", required=True, type=Path, help="pinned R1 source root")
parser.add_argument("--kernel-include", required=True, type=Path, help="exported usr/include of the selected kernel")
parser.add_argument("--profile", choices=["lineage-cp2a", "aosp-r1", "clang19-diagnostic"], default="lineage-cp2a",
                    help="default: exact Lineage cp2a toolchain and language dialects")
parser.add_argument("--clang", help="optional override for compiler binary location (revision checked for R1 profiles)")
parser.add_argument("--resource-dir", type=Path, help="compiler resource directory for a relocated toolchain")
parser.add_argument("--relocatable-linker", help="optional ld.lld for separate -r module groups, not shared libraries")
parser.add_argument("--platform-companions", action="store_true",
                    help="also check the three pinned R1 framework sources used by the 24 vendor camera build")
parser.add_argument("--jpeg-core", action="store_true",
                    help="also compile the matching Qualcomm OMX core and compare its exports with JPEG's imports")
parser.add_argument("--owner-include", type=Path, help="private generated header directory (never copied)")
parser.add_argument("--out", required=True, type=Path, help="new directory for objects, diagnostics and hashes")
a = parser.parse_args()
if (a.platform_companions or a.jpeg_core) and not a.relocatable_linker:
    parser.error("--platform-companions and --jpeg-core require --relocatable-linker")
stage, android, kernel = (path.resolve() for path in (a.stage, a.android, a.kernel_include))
if a.stage.absolute() != stage or not stage.is_dir():
    parser.error("use a real staged source directory")
try:
    verify_stage(stage)
except (OSError, ValueError) as exc:
    parser.error(str(exc))
try:
    private_include = owner_include(a.owner_include) if a.owner_include else None
except (OSError, ValueError):
    parser.error("invalid owner include: use only the real header matching the 19.1 public manifest")
q = stage / "camera/QCamera2"
if not (kernel / "media/msmb_camera.h").is_file() or not (kernel / "linux/videodev2.h").is_file():
    parser.error("selected kernel's exported CAF and V4L2 UAPIs are required")
# An owner's local tuning can end up embedded in .o files or named in .d
# files. Never make these outputs public by default.
# build/make core/binary.mk consumes Soong's exported standard defaults.
# The device's cp2a Lineage release flag overrides the AOSP compiler revision,
# not the C/C++ standards. Neither native Clark camera module overrides them.
revision, c_std, cpp_std = {
    "lineage-cp2a": ("r596125", "gnu23", "gnu++20"),
    "aosp-r1": ("r584948", "gnu23", "gnu++20"),
    "clang19-diagnostic": ("r584948", "gnu11", "gnu++17"),
}[a.profile]
toolchain = android / ("prebuilts/clang/host/linux-x86/clang-" + revision)
clang = a.clang or ("clang" if a.profile == "clang19-diagnostic" else str(toolchain/"bin/clang"))
version = subprocess.check_output([clang, "--version"], text=True).splitlines()[0]
clang_version = re.search(r"\bclang version (\d+\.\d+\.\d+)", version)
if not clang_version or (a.profile == "clang19-diagnostic" and not clang_version[1].startswith("19.")):
    parser.error("compiler does not match the requested Clang profile")
if a.profile != "clang19-diagnostic" and ("based on " + revision + ")") not in version:
    parser.error("compiler does not match the selected Android revision")
linker_version = None
if a.relocatable_linker:
    linker = subprocess.check_output([a.relocatable_linker, "--version"], text=True).splitlines()[0]
    linker_version = re.search(r"\bLLD (\d+\.\d+\.\d+)", linker)
    if not linker_version:
        parser.error("--relocatable-linker must be ld.lld")
resource = a.resource_dir or Path(subprocess.check_output([clang, "-print-resource-dir"], text=True).strip())
if not (resource/"include/stddef.h").is_file() or not (toolchain/"android_libc++/platform/arm/include/c++/v1/__config_site").is_file():
    parser.error("compiler resource headers or matching ARM platform libc++ configuration are missing")
if not (toolchain/"include/c++/v1/__config").is_file():
    parser.error("matching platform libc++ common headers are missing")
platform = a.profile == "lineage-cp2a"
try:
    common_flags, cpp_flags, target_flags, late_flags = lineage_cp2a(android) if platform else ([], [], [], [])
except (OSError, ValueError) as exc:
    parser.error(str(exc))
# Platform Android.mk modules set neither LOCAL_SDK_VERSION nor LOCAL_MIN_SDK_VERSION.
# Make's current-platform target suffix is 10000 (core/binary.mk); not the OS targetSdk.
target_triple = "armv7a-linux-androideabi" + ("10000" if platform else "37")
os.umask(0o077)
a.out.mkdir(mode=0o700, exist_ok=False)
print(f"Profile: {a.profile}; {c_std}/{cpp_std}; platform libc++ {revision}; "
      f"Clang {clang_version[1]}; LLD {linker_version[1] if linker_version else 'not requested'}; target {target_triple}")
basic = [clang, "-resource-dir=" + str(resource), "--target=" + target_triple, "-fPIC", "-nostdinc"]
system_c = [resource/"include", android/"bionic/libc/include", android/"bionic/libc/kernel/uapi/asm-arm",
            android/"bionic/libc/kernel/uapi", android/"bionic/libc/kernel/android/uapi"]
system_cxx = [toolchain/"android_libc++/platform/arm/include/c++/v1", toolchain/"include/c++/v1"]
incs = [kernel, q/"stack/common", q/"stack/mm-camera-interface/inc", q/"stack/mm-jpeg-interface/inc",
        stage/"camera/mm-image-codec/qomx_core", stage/"camera/mm-image-codec/qexif"]
incs += [android/s for s in """hardware/libhardware/include_all system/core/libcutils/include
 system/core/libsystem/include system/core/libutils/include system/logging/liblog/include
 system/media/camera/include frameworks/native/headers/media_plugin/media/openmax""".split()]
cxx_incs = [q, q/"HAL", q/"HAL3", q/"util"]
cxx_incs += [android/s for s in """system/media/private/camera/include system/libbase/include
 frameworks/native/libs/nativewindow/include frameworks/native/libs/ui/include frameworks/native/libs/binder/include
 frameworks/av/camera/include frameworks/av/media/libstagefright/include hardware/qcom-caf/msm8994/display/libgralloc
 hardware/qcom-caf/msm8994/display/libqdutils hardware/qcom-caf/msm8994/media/libstagefrighthw
 frameworks/native/headers/media_plugin/media/hardware frameworks/native/headers/media_plugin
 frameworks/native/opengl/include""".split()]
families = [(q/"stack/mm-camera-interface", ["-DVENUS_PRESENT"], "c", 6,
             "libmmcamera_interface", {"camera_open", "get_num_of_cameras"}),
            (q/"stack/mm-jpeg-interface", ["-DMM_JPEG_CONCURRENT_SESSIONS_COUNT=1", "-DMM_JPEG_USE_PIPELINE"],
             "c", 7, "libmmjpeg_interface", {"jpeg_open"}),
            (q, ["-DDEFAULT_DENOISE_MODE_ON", "-DHAL3", "-DHAS_MULTIMEDIA_HINTS", "-DVANILLA_HAL",
                 "-DUSE_MEDIA_EXTENSIONS", "-D__ANDROID_VNDK__", "-D__ANDROID_VENDOR__"],
             "cpp", 22, "camera.msm8992", {"HMI"}),
            (stage/"camera/sensor_ack", ["-Os", "-Werror", "-fvisibility=hidden",
             "-D__ANDROID_VNDK__", "-D__ANDROID_VENDOR__"], "c", 1, "libtalkman_sensor_ack",
             {"talkman_sensor_ack_latest_v1"})]
omx_exports = {"OMX_Init", "OMX_Deinit", "OMX_GetHandle", "OMX_FreeHandle"}
if a.jpeg_core:
    # Its own Android.mk lists this C source and deliberately uses -O0.
    families.append((stage/"camera/mm-image-codec/qomx_core",
                     ["-Werror", "-g", "-O0", "-D__ANDROID_VNDK__", "-D__ANDROID_VENDOR__"],
                     "c", 1, "libqomx_core", omx_exports))


def compile_one(path, label, cpp, flags, prefix=""):
    cmd = basic + common_flags + (cpp_flags if cpp else []) + target_flags
    if platform and cpp:
        cmd += ["-fno-rtti"]  # build/make core/binary.mk default
    cmd += ["-Wall", "-Wextra"]
    if cpp:
        cmd += ["-Wno-unused-parameter", "-Wno-unreachable-code-loop-increment"]  # donor HAL module
    for header in (system_cxx if cpp else []) + system_c:
        cmd += ["-isystem", str(header)]
    for header in incs + (cxx_incs if cpp else []):
        cmd += ["-I", str(header)]
    if private_include and path == q/"HAL3/QCamera3Channel.cpp":
        cmd += ["-iquote", str(private_include)]
    out = a.out / (prefix + path.stem + ".o")
    cmd += ["-D_ANDROID_", *flags, *late_flags, "-std=" + (cpp_std if cpp else c_std),
            "-MD", "-MF", str(out.with_suffix(".d")), "-c", str(path), "-o", str(out)]
    result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out.with_suffix(".log").write_bytes(result.stdout)
    if result.returncode:
        print(f"BLOCKED {label} (see {out.stem}.log)")
        return None
    data = out.read_bytes()
    # ELF32, little-endian, ET_REL, EM_ARM. A host object must never pass.
    if data[:6] != b"\x7fELF\x01\x01" or data[16:20] != b"\x01\x00\x28\x00":
        raise SystemExit(f"{out}: not an ARM32 relocatable object")
    # Never emit any object fingerprint in an owner-assisted run.
    if not private_include and path == q/"HAL3/QCamera3Channel.cpp":
        raise SystemExit("Channel resolved tuning outside the explicit owner path; not qualified")
    tag = "" if private_include else hashlib.sha256(data).hexdigest()
    print(f"PASS {label} {tag}".rstrip())
    return out


def symbols(rel):
    sym = subprocess.check_output(["readelf", "--wide", "-s", str(rel)], text=True)
    rows = [r for l in sym.splitlines() if len(r := l.split()) >= 8 and r[4] in ("GLOBAL", "WEAK")]
    return {r[7] for r in rows if r[6] != "UND"}, {r[7] for r in rows if r[6] == "UND"}


# Read the actual LOCAL_SRC_FILES entries in these pinned fragments,
# not every .cpp in the tree. Some files (e.g. cam_intf.c) aren't listed.
all_ok = True
try:
    # Validate *all* source tokens and output names before compiling any TU.
    used = {"R1-CameraMetadata", "R1-CameraParameters", "R1-VendorTagDescriptor", "camera.msm8992.with-r1-companions.rel"}
    used.update(module + ".rel" for _, _, _, _, module, _ in families)
    plans = {d: source_list(stage, d, k, n, used) for d, _, k, n, _, _ in families}
except (OSError, ValueError) as exc:
    parser.error(str(exc))
jpeg_imports = None
for directory, flags, kind, count, module, expected in families:
    sources = plans[directory]
    objects = []
    for path in sources:
        out = compile_one(path, path.relative_to(stage), kind == "cpp", flags)
        if out is None:
            all_ok = False
        else:
            objects.append(str(out))
    print(f"{directory.relative_to(stage)}: {len(objects)}/{len(sources)}")
    if a.relocatable_linker and len(objects) == len(sources):
        rel = a.out / (module + ".rel.o")
        subprocess.run([a.relocatable_linker, "-m", "armelf_linux_eabi", "-r", *objects, "-o", str(rel)], check=True)
        defined, unresolved = symbols(rel)
        if module == "libmmjpeg_interface":
            jpeg_imports = unresolved
        if module == "libqomx_core":
            if jpeg_imports is None:
                print("BLOCKED JPEG/OMX export check: incomplete JPEG module")
                all_ok = False
            elif (defined & jpeg_imports) != omx_exports:
                raise SystemExit("unexpected JPEG/OMX symbol contract; do not combine donor families")
            else:
                print("JPEG/OMX import match (separate modules): " + ", ".join(sorted(omx_exports)))
        if not expected <= defined:
            raise SystemExit(f"{module}: missing expected definitions {expected - defined}")
        print(f"REL {module}: defines {', '.join(sorted(expected))}; {len(unresolved)} distinct unresolved names")
    if a.platform_companions and directory == q:
        # Source list from the 24 HAL's Android.mk, frameworks/av @ a4cbc7e.
        pins = {"CameraMetadata": "f68c2b5c31499ae6b99d841ff2ff4ddaf2bfbe6d8c942f86ca4d2125019fed96",
                "CameraParameters": "d3b0d8b1ea58abe82f274b2e74f7953f47008be87d02599a8d6b724ab744bd6d",
                "VendorTagDescriptor": "9310a6a2a40ece820e3b76c1b273d72b27cecb48282285ef5b7af18c4d152498"}
        helpers = []
        for name, digest in pins.items():
            path = android/"frameworks/av/camera"/(name + ".cpp")
            if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                raise SystemExit(f"unreviewed R1 companion source: {name}")
            obj = compile_one(path, path.relative_to(android), True, flags, "R1-")
            if obj:
                helpers.append(str(obj))
            else:
                all_ok = False
        if len(helpers) == len(pins) and len(objects) == len(sources):
            # Same-module framework helpers only; mmcamera and mmjpeg remain separate.
            second = a.out / "camera.msm8992.with-r1-companions.rel.o"
            subprocess.run([a.relocatable_linker, "-m", "armelf_linux_eabi", "-r",
                            str(rel), *helpers, "-o", str(second)], check=True)
            now_defined, now_unresolved = symbols(second)
            if "HMI" not in now_defined:
                raise SystemExit("companion link lost HMI")
            print(f"REL HAL + R1 companions: {len(unresolved-now_unresolved)} original names resolved; "
                  f"{len(now_unresolved-unresolved)} new; {len(now_unresolved)} distinct unresolved; defines HMI")
        else:
            print("BLOCKED HAL + R1 companions: incomplete HAL or companion object group")
print("Object check only. No shared-library link, Soong image, boot or hardware test.")
print("PRODUCT LINK NOT READY: no qualified libtalkman_camera_compat implementation.")
sys.exit(0 if all_ok else 1)
