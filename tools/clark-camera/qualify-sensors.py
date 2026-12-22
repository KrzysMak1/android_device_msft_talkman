#!/usr/bin/env python3
"""Isolated Clark source object check; never build a product or operate hardware."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shlex
import subprocess as sp
import sys
import tempfile

from platform_flags import lineage_cp2a

HERE = Path(__file__).resolve().parent
CLARK = "f076a41f20280b1245ff5394fb38c4a926066720"
ANGLER = "7315bed7d54f1da2c1c45b6be511f31293fa3bae"
REAR = "camera/sensors/imx230_long_exposure"
FRONT = "camera/sensors/ducati"
ACT = "camera/actuators/talkman_bu24210"
# Only public source files actually in the quoted-include closure. No blobs,
# private register headers, prebuilt still actuator profile, or active makefiles.
SOURCES = {
    REAR: "clark_sensor_abi.h gain_snapshot.h imx230_longexp_wrapper.c native_guard.h native_modes.h "
          "native_ready.h native_roi_profile.h pdaf_sensor_regs.h windows_geometry.c winmodes.c "
          "winmodes_dpcm.inc winmodes_native.inc winmodes_policy.h",
    FRONT: "ducati_clark_abi.h ducati_lib.c",
    ACT: "libactuator_talkman_bu24210.c libactuator_talkman_bu24210_camcorder.c",
    "camera/sensor_ack": "register_table.h",
    "camera/windows_af": "af_lens_range.h af_pdaf.h",
}
# The two checksum predicates below are also cross-checked against the
# donor's public extraction manifest, not a local user's modified checkout.
HEADERS = {
    "rear": ("pdaf_dcc_regs.h", 1344, "8f63c32aa6ee99835e26123f520324a44ed7d94beaed56810059d6de818884c8"),
    "front": ("ducati_dcc_tables.h", 28715, "1f2d8bfdf996dccef07ae5076417994c3b6839e9a8d25c547a33293ea51d2ba1"),
}
# Only these declared source modules are allowed. The still actuator profile is
# a BUILD_PREBUILT, never inspected or substituted with a similar C file.
MODULES = {REAR: {"libmmcamera_mot_imx230_longexp"}, FRONT: {"libmmcamera_ducati"},
           ACT: {"libactuator_talkman_bu24210","libactuator_talkman_bu24210_camcorder"}}
OWNERS = {f"{REAR}/imx230_longexp_wrapper.c":"rear",f"{REAR}/winmodes.c":"rear",
          f"{FRONT}/ducati_lib.c":"front"}


def selected_jobs(blob):
    board=blob(CLARK,"BoardConfig.mk").decode()
    for flag in ("TALKMAN_PDAF_SENSOR_LAB","TALKMAN_WINGAINSPLIT_LAB"):
        if not re.search(r"^"+flag+r"\s*:=\s*true\s*$",board,re.M):
            raise ValueError("the reviewed source-build branch is not selected")
    product=blob(CLARK,"device.mk").decode().split("# Camera —")[1].split("# Display")[0]
    jobs=[]
    installed={name for mods in MODULES.values() for name in mods}|{"libactuator_talkman_bu24210_camera"}
    if not installed <= set(re.findall(r"\blib[a-zA-Z0-9_]+\b",product)):
        raise ValueError("not the reviewed Clark sensor product list")
    for group,modules in MODULES.items():
        found=set()
        txt=blob(CLARK,group+"/Android.mk").decode().replace("\\\n"," ")
        for block in txt.split("include $(CLEAR_VARS)")[1:]:
            mode=re.search(r"^include \$\((BUILD_SHARED_LIBRARY|BUILD_PREBUILT)\)",block,re.M)
            if not mode: raise ValueError("unrecognized sensor build declaration")
            def var(name):
                return re.search(r"^LOCAL_"+name+r"\s*:=\s*([^\n]*)",block,re.M)[1].strip()
            module=var("MODULE")
            if group==ACT and module=="libactuator_talkman_bu24210_camera" and mode[1]!="BUILD_PREBUILT":
                raise ValueError("the selected still-camera actuator profile has changed")
            if mode[1]!="BUILD_SHARED_LIBRARY" or module not in modules: continue
            if module in found: raise ValueError("ambiguous sensor module")
            found.add(module)
            flags=shlex.split(var("CFLAGS"))
            for name in var("SRC_FILES").split():
                if name not in SOURCES[group].split() or not name.endswith(".c"):
                    raise ValueError("unexpected source token in pinned sensor build fragment")
                rel=group+"/"+name
                jobs.append((rel,flags,OWNERS.get(rel)))
        if found!=modules: raise ValueError("missing reviewed source module")
    if len(jobs)!=6: raise ValueError("unexpected selected source count")
    return jobs



def validate_header(path, kind):
    name, size, expected = HEADERS[kind]
    # Require a genuine regular input, not a symlink or an unbounded stream.
    if path.name != name or path.absolute() != path.resolve(strict=True) or not path.is_file() or path.stat().st_size != size:
        raise ValueError(f"{kind}: invalid owner header")
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError(f"{kind}: does not match the baseline manifest")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--repo", required=True, type=Path, help="local device repository containing both exact source pins")
    p.add_argument("--vendor-mk", type=Path, action="append", required=True, help="selected vendor Make declaration(s)")
    p.add_argument("--android", required=True, type=Path, help="reviewed R1 Android source checkout")
    p.add_argument("--kernel-include", required=True, type=Path, help="selected kernel exported usr/include")
    p.add_argument("--toolchain", required=True, type=Path, help="complete r596125 compiler and platform libc++ directory")
    p.add_argument("--clang", type=Path, help="optional relocated real r596125 compiler")
    p.add_argument("--rear-header", type=Path, help="optional verified local generated rear header")
    p.add_argument("--front-header", type=Path, help="optional verified local generated front header")
    p.add_argument("--out", required=True, type=Path, help="new private scratch directory outside both source trees")
    a = p.parse_args()
    repo, android, uapi, tc = [x.resolve(strict=True) for x in (a.repo, a.android, a.kernel_include, a.toolchain)]
    out = a.out.absolute()
    if (out != out.resolve() or out.exists() or out.is_symlink() or
            out.is_relative_to(repo) or out.is_relative_to(android)):
        raise ValueError("use a new, real scratch output directory outside the source trees")
    env = dict(os.environ, GIT_ALLOW_PROTOCOL="file", GIT_NO_LAZY_FETCH="1", GIT_TERMINAL_PROMPT="0")
    def blob(rev, fn):
        return sp.check_output(["git", "--no-replace-objects", "-C", repo, "cat-file", "blob", rev+":"+fn], env=env)
    jobs = selected_jobs(blob)
    manifest = blob(CLARK,"extract/sha256-manifest.txt").decode().splitlines()
    supplied = {}
    for kind, path in (("rear",a.rear_header), ("front",a.front_header)):
        name, size, checksum = HEADERS[kind]
        dirname = REAR if kind == "rear" else FRONT
        key = f"{checksum}\t{size}\tlumia\t@device/{dirname}/{name}\twin:table:"
        if sum(line.startswith(key) for line in manifest) != 1:
            raise ValueError(f"{kind}: missing expected source manifest entry")
        if path:
            try: validate_header(path,kind)
            except (OSError,ValueError): raise ValueError(f"{kind}: invalid owner input; no output written") from None
            supplied[kind] = path.resolve()
    cc = a.clang or tc/"bin/clang"
    if "based on r596125)" not in sp.check_output([cc,"--version"],text=True).splitlines()[0]:
        raise ValueError("use the selected Android Clang r596125")
    res = Path(sp.check_output([cc,"-print-resource-dir"],text=True).strip())
    sysinc = [res/"include",android/"bionic/libc/include",android/"bionic/libc/kernel/uapi/asm-arm",
              android/"bionic/libc/kernel/uapi",android/"bionic/libc/kernel/android/uapi"]
    if not (uapi/"media/msm_camsensor_sdk.h").is_file(): raise ValueError("real kernel UAPI required")
    glob, _, arch, late = lineage_cp2a(android)
    base = [cc,"--target=armv7a-linux-androideabi10000","-fPIC","-nostdinc",*glob,*arch,"-std=gnu23",
            "-D__ANDROID_VNDK__","-D__ANDROID_VENDOR__"]
    for h in sysinc: base += ["-isystem",h]
    for h in (android/"system/core/libcutils/include",android/"system/logging/liblog/include",uapi):
        base += ["-I",h]
    os.umask(0o077)
    # No output for a mismatching family or an invalid input. No vendor files read.
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        stage = Path(tmp)
        for group, names in SOURCES.items():
            (stage/group).mkdir(parents=True,exist_ok=True)
            for name in names.split():
                (stage/group/name).write_bytes(blob(CLARK,f"{group}/{name}"))
        q = stage/"q"; (q/"stack/common").mkdir(parents=True)
        for name in ("cam_types.h","cam_intf.h"):
            (q/"stack/common"/name).write_bytes(blob(CLARK, "camera/QCamera2/stack/common/"+name))
        gate=[sys.executable,HERE.parent/"check-camera-family.py","--expect","clark","--qcamera",q]
        for mk in a.vendor_mk: gate+=["--vendor-mk",mk]
        g=sp.run(gate,capture_output=True)
        if g.returncode: raise ValueError("selected vendor declarations are unknown, duplicate or not Clark")
        # Angler's PUBLIC descriptor header is a control for the ABI witness only.
        # It is never in the include path of the six Clark module objects.
        witness = stage/"abi";witness.mkdir()
        (witness/"angler_sensor_abi.h").write_bytes(blob(ANGLER,"camera-sensors/imx230/angler_sensor_abi.h"))
        ws = witness/"witness.c"
        ws.write_text('#include "ducati_clark_abi.h"\n#include "angler_sensor_abi.h"\n'
            '_Static_assert(sizeof(void*)==4 && sizeof(struct ducati_sensor_lib)==0x1900 && '
            'sizeof(struct angler_sensor_descriptor)==0x17d0,"extent");\n'
            '_Static_assert(__builtin_offsetof(struct ducati_sensor_lib,chromatix)==0x1474 && '
            '__builtin_offsetof(struct angler_sensor_descriptor,tuning)==0x1484,"tuning");\n'
            '_Static_assert(__builtin_offsetof(struct ducati_sensor_lib,exposure)==0x1630 && '
            '__builtin_offsetof(struct angler_sensor_descriptor,exposure)==0x1668,"exposure");\n')
        check=sp.run([*base,"-I",stage/FRONT,*late,"-c",ws,"-o",witness/"w.o"],capture_output=True)
        if check.returncode: raise ValueError("public ARM32 sensor-family ABI witness failed")
        print("PASS distinct ARM32 Clark/Angler descriptor witness; selected declarations Clark")
        out.mkdir(mode=0o700,exist_ok=False)
        # One temporary include directory per authorized input. The original owner
        # directory never goes on the compile command. No owner header is copied.
        for kind, path in supplied.items():
            (stage/kind).mkdir()
            (stage/kind/HEADERS[kind][0]).symlink_to(path)
        passed=0
        for rel,flags,kind in jobs:
            src=stage/rel; obj=out/(src.stem+".o")
            cmd=[*base,*flags,*late]
            if kind in supplied: cmd+=["-iquote",stage/kind]
            cmd+=["-MD","-MF",obj.with_suffix(".d"),"-c",src,"-o",obj]
            result=sp.run(cmd,capture_output=True)
            obj.with_suffix(".log").write_bytes(result.stdout+result.stderr)
            if result.returncode:
                print(f"BLOCKED {rel}; see local {obj.stem}.log"); continue
            with obj.open("rb") as f: hdr=f.read(20)
            if hdr[:6]!=b"\x7fELF\1\1" or hdr[16:20]!=b"\1\0(\0":
                raise ValueError("output is not ARM32 ELF ET_REL")
            deps=obj.with_suffix(".d").read_text()
            observed={k for k,(n,_,_) in HEADERS.items() if n in deps}
            if observed != ({kind} if kind else set()) or (kind and kind not in supplied):
                raise ValueError("unexpected generated header provenance")
            print("PASS",rel); passed+=1
        for kind,path in supplied.items():
            try: validate_header(path,kind)
            except (ValueError,OSError): raise ValueError("an owner input changed during compilation; discard output") from None
        print(f"{passed}/6 selected Clark source objects; still-camera actuator is a separate prebuilt, not checked.")
        print("Object check only. No product modules, linking, hardware operations or image tests.")
        return 0 if passed==6 else 1


if __name__=="__main__":
    try: sys.exit(main())
    except (OSError,ValueError,sp.CalledProcessError) as exc:
        # Owner input locations never appear in overview messages.
        print("FAIL:",str(exc) if isinstance(exc,ValueError) else "missing prerequisite or failed public source operation",
              file=sys.stderr)
        sys.exit(2)
