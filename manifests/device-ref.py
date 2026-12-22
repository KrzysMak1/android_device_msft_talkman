#!/usr/bin/env python3
"""Opt-in device-only repo manifest selection. Never fetch or change a checkout."""

import re
import subprocess
import sys
from pathlib import Path
from xml.dom import minidom
from xml.parsers.expat import ExpatError

NAME = "KrzysMak1/android_device_msft_talkman"
PATH = "device/msft/talkman"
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


def write_manifest(path, ref):
    doc = minidom.parse(str(path))
    projects = [n for n in doc.getElementsByTagName("project")
                if n.getAttribute("name") == NAME or n.getAttribute("path") == PATH]
    if len(projects) != 1:
        raise ValueError("expected exactly one Talkman device name/path in the local manifest")
    project = projects[0]
    if (project.parentNode is not doc.documentElement or doc.documentElement.tagName != "manifest"
            or project.getAttribute("name") != NAME or project.getAttribute("path") != PATH
            or project.getAttribute("remote") != REMOTE or project.hasAttribute("upstream")):
        raise ValueError("unexpected Talkman device project mapping; manifest left unchanged")
    # Repo uses the remote's alias (or its name) to form local tracking refs.
    remotes = [n for n in doc.getElementsByTagName("remote") if n.getAttribute("name") == REMOTE]
    if (len(remotes) != 1 or remotes[0].hasAttribute("alias") or
            remotes[0].getAttribute("fetch") != "https://github.com/"):
        raise ValueError("unexpected Talkman Git remote mapping")
    project.setAttribute("revision", ref)
    path.write_bytes(doc.toxml(encoding="UTF-8"))


def verify(top, ref):
    device = top / PATH
    if not (device / ".git").exists():
        raise ValueError(f"{PATH}: missing repo checkout")
    def commit(rev):
        return subprocess.check_output(["git", "-C", str(device), "rev-parse", "--verify",
                                        rev + "^{commit}"], text=True).strip()
    if ref.startswith("refs/heads/"):
        expected = commit("refs/remotes/" + REMOTE + "/" + ref[len("refs/heads/"):])
    else:
        expected = ref
    actual = commit("HEAD")
    if actual != expected:
        raise ValueError(f"{PATH}: expected {expected} for {ref}, checked out {actual}")
    if subprocess.check_output(["git", "-C", str(device), "status", "--porcelain"]):
        raise ValueError(f"{PATH}: selected checkout is dirty; use a clean directory")
    print(f"Verified {PATH}: {actual} ({ref})", flush=True)


if __name__ == "__main__":
    try:
        if len(sys.argv) == 3 and sys.argv[1] == "canonical":
            print(canonical(sys.argv[2]))
        elif len(sys.argv) == 4 and sys.argv[1] in ("write", "verify"):
            ref = canonical(sys.argv[3])
            (write_manifest if sys.argv[1] == "write" else verify)(Path(sys.argv[2]), ref)
        else:
            raise ValueError("expected canonical REF, write FILE REF, or verify ROOT REF")
    except (ValueError, OSError, ExpatError, subprocess.CalledProcessError) as err:
        sys.exit(f"device-ref: {err}")
