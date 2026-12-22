#!/usr/bin/env python3
"""Static check that the mixer paths the audio configs name are defined.

Covers nested <path> references in every mixer file, the playback and voice
paths of each backend named in audio_platform_info.xml, and that no path is
defined twice. It does not check controls against the kernel.
"""
import argparse
from pathlib import Path
import xml.etree.ElementTree as ET

MIXERS = ("mixer_paths.xml", "sound_trigger_mixer_paths.xml", "sound_trigger_mixer_paths_wcd9330.xml")
# The paths the HAL builds as "<usecase> <backend>" for each output backend.
USECASES = {
    "speaker": ("deep-buffer-playback", "low-latency-playback", "audio-ull-playback",
                "compress-offload-playback", "voice-call"),
    "speaker-and-headphones": ("deep-buffer-playback", "low-latency-playback",
                               "audio-ull-playback", "compress-offload-playback", "voice-call"),
    "speaker-and-bt-sco": ("deep-buffer-playback", "low-latency-playback",
                           "audio-ull-playback", "voice-call"),
    # Only the voice call has a wideband path; wideband HFP is off (system.prop).
    "speaker-and-bt-sco-wb": ("voice-call",),
}


def check(directory):
    errors = []
    defined = {}
    for name in MIXERS:
        root = ET.parse(directory / name).getroot()
        names = [p.get("name") for p in root.findall("path")]
        errors += [f"{name}: path defined twice: {n}" for n in sorted(set(names)) if names.count(n) > 1]
        for path in root.findall("path"):
            errors += [f"{name}: {path.get('name')}: undefined path {ref.get('name')}"
                       for ref in path.findall(".//path") if ref.get("name") not in names]
        defined[name] = set(names)
    info = ET.parse(directory / "audio_platform_info.xml")
    backends = {d.get("backend") for d in info.findall("backend_names/device")}
    for backend in sorted(backends):
        if backend not in USECASES:
            errors.append(f"audio_platform_info.xml: backend {backend} not covered by this check")
            continue
        errors += [f"mixer_paths.xml: missing path '{use} {backend}'" for use in USECASES[backend]
                   if f"{use} {backend}" not in defined["mixer_paths.xml"]]
    return errors


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, nargs="?", default=Path(__file__).resolve().parent)
    errors = check(parser.parse_args().directory)
    if errors:
        raise SystemExit("\n".join(errors))
    print("mixer path references: OK")
