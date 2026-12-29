#!/usr/bin/env python3
"""Opt-in Talkman device/kernel manifest selection. Never fetch or change a checkout."""

import re
import subprocess
import sys
from pathlib import Path
from xml.dom import minidom
from xml.parsers.expat import ExpatError

PROJECTS = {
    "device": ("KrzysMak1/android_device_msft_talkman", "device/msft/talkman"),
    "kernel": ("KrzysMak1/android_kernel_mmo_msm8994", "kernel/mmo/msm8994"),
}
REMOTE = "gh"


def canonical(value):
    if re.fullmatch(r"[a-fA-F0-9]{40}", value):
        return value.lower()
    branch = value.removeprefix("refs/heads/")
    if (branch == "HEAD" or value.startswith("refs/") and not value.startswith("refs/heads/")
            or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._/-]*", branch)
            or branch == value and re.fullmatch(r"[a-fA-F0-9]{4,39}", value)):
        raise ValueError("use a full 40-hex commit SHA or a branch (not tags or revision expressions)")
    ref = "refs/heads/" + branch
    subprocess.run(["git", "check-ref-format", ref], check=True)
    return ref


def selected_project(doc, kind):
    name, checkout_path = PROJECTS[kind]
    projects = [n for n in doc.getElementsByTagName("project")
                if n.getAttribute("name") == name or n.getAttribute("path") == checkout_path]
    if len(projects) != 1:
        raise ValueError(f"expected exactly one Talkman {kind} name/path in the local manifest")
    project = projects[0]
    if (project.parentNode is not doc.documentElement or doc.documentElement.tagName != "manifest"
            or project.getAttribute("name") != name or project.getAttribute("path") != checkout_path
            or project.getAttribute("remote") != REMOTE or project.hasAttribute("upstream")):
        raise ValueError(f"unexpected Talkman {kind} project mapping; manifest left unchanged")
    return project


def write_manifest(path, refs):
    doc = minidom.parse(str(path))
    # Repo uses the remote's alias (or its name) to form local tracking refs.
    remotes = [n for n in doc.getElementsByTagName("remote") if n.getAttribute("name") == REMOTE]
    if (len(remotes) != 1 or remotes[0].hasAttribute("alias") or
            remotes[0].getAttribute("fetch") != "https://github.com/"):
        raise ValueError("unexpected Talkman Git remote mapping")
    # Validate all requested project mappings before modifying the on-disk manifest.
    for kind, ref in refs.items():
        selected_project(doc, kind).setAttribute("revision", ref)
    path.write_bytes(doc.toxml(encoding="UTF-8"))


def verify(top, kind, ref):
    checkout_path = PROJECTS[kind][1]
    checkout = top / checkout_path
    if not (checkout / ".git").exists():
        raise ValueError(f"{checkout_path}: missing repo checkout")
    def commit(rev):
        return subprocess.check_output(["git", "-C", str(checkout), "rev-parse", "--verify",
                                        rev + "^{commit}"], text=True).strip()
    if ref.startswith("refs/heads/"):
        expected = commit("refs/remotes/" + REMOTE + "/" + ref[len("refs/heads/"):])
    else:
        expected = ref
    actual = commit("HEAD")
    if actual != expected:
        raise ValueError(f"{checkout_path}: expected {expected} for {ref}, checked out {actual}")
    if subprocess.check_output(["git", "-C", str(checkout), "status", "--porcelain", "--untracked-files=normal"]):
        raise ValueError(f"{checkout_path}: selected checkout is dirty; use a clean directory")
    return actual


if __name__ == "__main__":
    try:
        if len(sys.argv) == 3 and sys.argv[1] == "canonical":
            print(canonical(sys.argv[2]))
        elif len(sys.argv) == 5 and sys.argv[1] == "write-selected":
            refs = {kind: canonical(value) for kind, value in zip(("device", "kernel"), sys.argv[3:]) if value}
            if not refs:
                raise ValueError("no project revision selected")
            write_manifest(Path(sys.argv[2]), refs)
        elif len(sys.argv) == 4 and sys.argv[1] == "write":
            write_manifest(Path(sys.argv[2]), {"device": canonical(sys.argv[3])})
        elif len(sys.argv) == 4 and sys.argv[1] in ("verify", "verify-kernel", "verify-device-head", "verify-kernel-head"):
            command = sys.argv[1]
            kind = "kernel" if command in ("verify-kernel", "verify-kernel-head") else "device"
            ref = canonical(sys.argv[3])
            actual = verify(Path(sys.argv[2]), kind, ref)
            if command.endswith("-head"):
                print(actual, flush=True)
            else:
                print(f"Verified {PROJECTS[kind][1]}: {actual} ({ref})", flush=True)
        else:
            raise ValueError("expected canonical REF, write FILE REF, write-selected FILE DEVICE_REF KERNEL_REF, "
                             "verify ROOT DEVICE_REF, verify-kernel ROOT KERNEL_REF, "
                             "verify-device-head ROOT DEVICE_REF, or verify-kernel-head ROOT KERNEL_REF")
    except (ValueError, OSError, ExpatError, subprocess.CalledProcessError) as err:
        sys.exit(f"device-ref: {err}")
