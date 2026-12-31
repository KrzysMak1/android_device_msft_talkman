#!/usr/bin/env python3
"""Generate local API-v2 metadata for a Talkman ROM ZIP, without publishing it.

Supply --repo explicitly for the intended owner/name repository. This tool
only writes a JSON file; it does not sign, verify signatures, upload or install
packages. Keep the existing output name a17.json unless --out is provided.
"""

import argparse
import hashlib
import json
import os
import re
import sys
import zipfile

NAME_RE = re.compile(r"^lineage-(?P<version>[0-9.]+)-(?P<date>[0-9]{8})-"
                     r"(?P<type>[A-Za-z]+)-(?P<device>[A-Za-z0-9_]+)\.zip$")


def read_metadata(zf):
    text = zf.read("META-INF/com/android/metadata").decode()
    meta = {}
    for line in text.splitlines():
        key, sep, value = line.partition("=")
        if sep:
            meta[key.strip()] = value.strip()
    return meta


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("zip", help="ROM zip exactly as it is attached to the release")
    ap.add_argument("--tag", required=True, help="release tag")
    ap.add_argument("--repo", required=True, help="GitHub owner/name that holds the release")
    ap.add_argument("-o", "--out", default="a17.json", help="output file")
    args = ap.parse_args()

    filename = os.path.basename(args.zip)
    m = NAME_RE.match(filename)
    if not m:
        sys.exit(f"{filename}: not a lineage-<version>-<date>-<type>-<device>.zip name; "
                 "the Updater shows the name, keep the one the build made")

    if m["device"] != "talkman":
        sys.exit(f"{filename}: not a Lumia 950 (talkman) package")

    with zipfile.ZipFile(args.zip) as zf:
        meta = read_metadata(zf)

    if m["device"] not in meta.get("pre-device", "").split(","):
        sys.exit(f"{filename}: the zip is for {meta.get('pre-device')}, not {m['device']}")
    try:
        timestamp = int(meta["post-timestamp"])
        sdk = int(meta["post-sdk-level"])
    except (KeyError, ValueError):
        sys.exit(f"{filename}: post-timestamp or post-sdk-level missing in "
                 "META-INF/com/android/metadata")

    entry = {
        "datetime": timestamp,
        "type": m["type"],
        "version": m["version"],
        "files": [{
            "filename": filename,
            "os_patch_level": meta.get("post-security-patch-level", ""),
            "os_sdk_level": sdk,
            "sha256": sha256_of(args.zip),
            "size": os.path.getsize(args.zip),
            "url": f"https://github.com/{args.repo}/releases/download/{args.tag}/{filename}",
        }],
    }
    with open(args.out, "w") as f:
        json.dump([entry], f, indent=2)
        f.write("\n")
    print(f"{args.out}: {filename}, {entry['files'][0]['size']} bytes, datetime {timestamp}, "
          f"sdk {sdk}, sha256 {entry['files'][0]['sha256'][:16]}...")


if __name__ == "__main__":
    main()
