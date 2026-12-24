# Camera capture latency (offline A/B)

The main `talkman_perf.py bench` measures application startup and UI timing,
not the time needed to finish a capture. This separate tool accepts only
numeric timestamps collected by the owner; it never invokes ADB, opens photos,
or changes a phone. It does not itself optimize or measure the hardware.

## Input and procedure

Keep the camera (rear/front), lens, lighting, focus target, resolution,
capture mode, RAW/JPEG combination, flash, exposure, temperature, storage and
camera app/ROM versions fixed. Use one CSV per configuration and mode. Allow
the phone to settle before the first capture; use the same interval between
captures in baseline and candidate. For each configuration, record 20 or more
attempts if practical; repeat the session to check reproducibility.

Record the following three events in milliseconds on the **same monotonic
clock** within each attempt. A stopwatch or sanitized trace with known event
semantics can be used. Do not mix EXIF wall-clock time with monotonic time.

- `shutter_ms`: when the user requests the still capture.
- `preview_ms`: when ordinary preview becomes responsive again (define the
  observation consistently; not simply when a thumbnail appears).
- `file_ms`: when all requested outputs of this attempt are ready to open
  (in RAW+JPEG mode use the later completion, not the JPEG thumbnail).

An attempt that times out or does not show a measured milestone still belongs
in the CSV; leave the unobserved cell blank. Preview may return before or
after file completion. Never infer one timestamp from another or fill
unobserved values with zero.

```csv
shutter_ms,preview_ms,file_ms
1000,1250,7500
10000,10550,16100
20000,20500,
```

These rows are **synthetic examples**, not Talkman results. No labels, paths,
photos, EXIF, or other identifying fields belong in the file.

```
python3 camera_latency.py baseline.csv
python3 camera_latency.py baseline.csv candidate.csv
python3 -m unittest -v test_camera_latency
```

Each milestone reports the number of observed attempts, median, and nearest-
rank p95 (`ceil(0.95 * n)`, one-indexed). `both_ready` measures the time
until both preview and output are available; it exists only when both events
were observed. Comparisons are descriptive candidate-minus-baseline deltas,
negative meaning faster. The delta is omitted for a milestone if any attempt
lacks that milestone in either sample set. A very small sample gives a noisy
p95, not a significance claim.

Record image quality separately using the same-scene comparison: exact
capture settings, sharpness, exposure, colors, and RAW/JPEG integrity. A
shorter timing is not a valid quality-preserving optimization if output is
missing, fails to open, or image quality regresses.
