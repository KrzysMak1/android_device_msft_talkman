#!/usr/bin/env python3
"""Offline summary of two Linux 3.10 whole-MMC /proc/diskstats snapshots."""
import argparse
import json
import math
from pathlib import Path
import re


def parse(text, device):
    if not re.fullmatch(r"mmcblk[0-9]+", device):
        raise ValueError("choose a single whole MMC device, e.g. mmcblk0")
    selected = [line.split() for line in text.splitlines()
                if len(line.split()) >= 3 and line.split()[2] == device]
    if len(selected) != 1:
        raise ValueError("expected exactly one row for " + device)
    row = selected[0]
    # The selected 3.10 kernel exports exactly eleven stats after the name.
    numbers = row[:2] + row[3:]
    if len(row) != 14 or not all(re.fullmatch(r"[0-9]+", n) for n in numbers):
        raise ValueError("invalid Linux 3.10 diskstats row for " + device)
    return tuple(map(int, row[:2])), tuple(map(int, row[3:]))


def analyze(before, after, device, seconds, enabled):
    if not enabled:
        raise ValueError("I/O accounting must be confirmed enabled throughout")
    if not math.isfinite(seconds) or seconds <= 0:
        raise ValueError("elapsed monotonic seconds must be positive and finite")
    id_a, a = parse(before, device)
    id_b, b = parse(after, device)
    if id_a != id_b:
        raise ValueError("major/minor changed")
    if a[8] or b[8]:
        raise ValueError("in-flight requests at a window boundary")
    d = tuple(end - start for start, end in zip(a, b))
    if any(n < 0 for i, n in enumerate(d) if i != 8):
        raise ValueError("counter decreased; discard reset/wrap window")
    # Linux block statistics use 512-byte sectors independently of the
    # device's logical or physical sector size.
    return {
        "device": device,
        "elapsed_seconds": seconds,
        "read_iops": d[0] / seconds,
        "write_iops": d[4] / seconds,
        "read_mib_s": d[2] * 512 / 1048576 / seconds,
        "write_mib_s": d[6] * 512 / 1048576 / seconds,
        "read_mean_ms": d[3] / d[0] if d[0] else None,
        "write_mean_ms": d[7] / d[4] if d[4] else None,
        "busy_percent": d[9] / seconds / 10,
        "mean_queue_depth": d[10] / seconds / 1000,
        "no_completed_io": not (d[0] or d[4]),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--device", required=True)
    parser.add_argument("--seconds", required=True, type=float)
    parser.add_argument("--iostats-enabled-throughout", action="store_true")
    args = parser.parse_args()
    try:
        report = analyze(args.before.read_text(), args.after.read_text(),
                         args.device, args.seconds,
                         args.iostats_enabled_throughout)
    except (OSError, ValueError) as err:
        parser.error(str(err))
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
