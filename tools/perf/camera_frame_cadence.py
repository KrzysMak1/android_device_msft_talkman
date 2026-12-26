#!/usr/bin/env python3
"""Measure sensor metadata cadence from opt-in Talkman FRAME_META log lines.

This is not a recording FPS or image quality measurement. The sensor and
driver timestamps are separate clock observations; no cross-clock subtraction.
One token and camera ID per session; use a new token after session changes.
"""
import argparse
import json
import math
import re
import statistics

TOKEN = re.compile(r"[A-Za-z0-9_-]{1,60}\Z")
META = re.compile(
    r"\bFRAME_META token=([A-Za-z0-9_-]{1,60}) camera=([0-9]+)"
    r" requestFrame=([0-9]+) requestValid=(-?[0-9]+)"
    r" driverFrame=([0-9]+) captureTimestampNs=(-?[0-9]+)"
    r" driverTimestampNs=([0-9]+) urgentFrame=([0-9]+)"
    r" urgentValid=(-?[0-9]+)\s*$"
)


def stats(intervals):
    if not intervals:
        return {"intervals": 0, "median_ms": None, "p95_ms": None,
                "median_interval_fps": None}
    values = sorted(intervals)
    median = statistics.median(values)
    rank = math.ceil(.95 * len(values)) - 1
    return {"intervals": len(values), "median_ms": median / 1e6,
            "p95_ms": values[rank] / 1e6,
            "median_interval_fps": 1e9 / median}


def summarize(lines, token, camera):
    if not TOKEN.fullmatch(token) or token == "0":
        raise ValueError("use a non-zero valid frame diagnostic token")
    if not 0 <= camera <= 0xffffffff:
        raise ValueError("invalid camera ID")
    matches = valid = invalid = duplicate = gaps = missing = resets = 0
    sensor_intervals, driver_intervals = [], []
    previous = None
    for line in lines:
        match = META.search(line)
        if not match or match[1] != token or int(match[2]) != camera:
            continue
        matches += 1
        frame, request_valid, driver_frame, sensor, driver, _, _ = map(
            int, match.groups()[2:])
        if (request_valid != 1 or not 0 <= frame <= 0xffffffff
                or not 0 <= driver_frame <= 0xffffffff
                or not 0 < sensor <= 0x7fffffffffffffff
                or not 0 < driver <= 0xffffffffffffffff):
            invalid += 1
            previous = None
            continue
        valid += 1
        current = (frame, driver_frame, sensor, driver)
        if previous is not None:
            if current == previous:
                duplicate += 1
                continue
            old_frame, old_driver_frame, old_sensor, old_driver = previous
            if (frame <= old_frame or driver_frame <= old_driver_frame
                    or sensor <= old_sensor or driver <= old_driver):
                resets += 1
            elif frame != old_frame + 1 or driver_frame != old_driver_frame + 1:
                gaps += 1
                missing += frame - old_frame - 1
            else:
                sensor_intervals.append(sensor - old_sensor)
                driver_intervals.append(driver - old_driver)
        previous = current
    return {"token": token, "camera": camera, "metadata_records": matches,
            "valid_records": valid, "invalid_records": invalid,
            "exact_duplicate_records": duplicate, "gap_intervals": gaps,
            "unobserved_request_numbers": missing, "discontinuities": resets,
            "sensor_cadence": stats(sensor_intervals),
            "driver_cadence": stats(driver_intervals),
            "interpretation": "adjacent request and driver frame metadata only; not recording FPS"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", help="saved logcat text; no device access")
    parser.add_argument("--token", required=True)
    parser.add_argument("--camera", required=True, type=int)
    args = parser.parse_args()
    try:
        with open(args.log, encoding="utf-8", errors="replace") as stream:
            result = summarize(stream, args.token, args.camera)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
