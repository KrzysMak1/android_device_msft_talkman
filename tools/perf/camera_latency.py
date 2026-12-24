#!/usr/bin/env python3
"""Compare owner-supplied capture timestamps offline (no device or image access)."""

import argparse
import csv
import json
import math
import statistics

FIELDS = ["shutter_ms", "preview_ms", "file_ms"]


def read_capture_timings(stream):
    reader = csv.reader(stream, strict=True)
    if next(reader, None) != FIELDS:
        raise ValueError("CSV must have exactly " + ",".join(FIELDS))
    result = []
    for line, row in enumerate(reader, 2):
        if len(row) != len(FIELDS):
            raise ValueError("invalid row %d" % line)
        try:
            values = [float(value) if value.strip() else None for value in row]
        except ValueError:
            raise ValueError("non-numeric timestamp in row %d" % line) from None
        begin = values[0]
        if (begin is None
                or any(not math.isfinite(v) or not 0 <= v <= 2**53 for v in values if v is not None)
                or any(v < begin for v in values[1:] if v is not None)):
            raise ValueError("invalid timestamp in row %d" % line)
        result.append(tuple(None if v is None else v - begin for v in values[1:]))
    if not result:
        raise ValueError("no measurements")
    return result


def _stats(values):
    values = sorted(v for v in values if v is not None)
    if not values:
        return {"n": 0, "median_ms": None, "p95_ms": None}
    return {"n": len(values), "median_ms": statistics.median(values),
            "p95_ms": values[math.ceil(0.95 * len(values)) - 1]}


def summarize(samples):
    return {"attempts": len(samples),
            "preview_return": _stats(p for p, _ in samples),
            "file_ready": _stats(f for _, f in samples),
            "both_ready": _stats(max(p, f) if p is not None and f is not None
                                 else None for p, f in samples)}


def compare(a, b):
    result = {}
    for key in ("preview_return", "file_ready", "both_ready"):
        if a[key]["n"] != a["attempts"] or b[key]["n"] != b["attempts"]:
            result[key] = {"reason": "incomplete samples", "delta_median_ms": None,
                           "delta_p95_ms": None}
        else:
            result[key] = {"reason": "descriptive only",
                           "delta_median_ms": b[key]["median_ms"] - a[key]["median_ms"],
                           "delta_p95_ms": b[key]["p95_ms"] - a[key]["p95_ms"]}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", help="CSV of baseline measurements")
    parser.add_argument("candidate", nargs="?", help="optional CSV of candidate measurements")
    args = parser.parse_args()
    try:
        def load(path):
            with open(path, newline="", encoding="utf-8") as stream:
                return summarize(read_capture_timings(stream))
        a = load(args.baseline)
        result = {"baseline": a}
        if args.candidate:
            b = load(args.candidate)
            result.update(candidate=b, difference=compare(a, b))
    except (OSError, ValueError, csv.Error):
        parser.error("could not parse numeric capture timing CSV")
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
