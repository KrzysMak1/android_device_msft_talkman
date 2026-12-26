# Camera metadata cadence, before testing new sensor modes

The existing opt-in HAL `FRAME_META` diagnostic (property
`persist.camera.talkman.framediag`) reports both the actual capture timestamp
and driver buffer timestamp, along with their distinct frame identifiers.
Use one fresh token per camera session and record the ordinary camera settings,
stream dimensions, lighting, and requested FPS separately. The existing HAL
logging is bounded; the tool never changes sensor programming or accesses ADB.

Given an owner-supplied saved log:

```sh
python3 tools/perf/camera_frame_cadence.py owner-capture.log --token trial --camera 0
```

The report includes the number of usable consecutive metadata intervals,
median and nearest-rank p95 intervals, median-interval FPS, skipped gaps,
and discontinuities. It compares timestamp differences only within each
existing clock, never across sensor and driver clock domains. Repeated exact
metadata, missing request observations and non-increasing sequence/timestamp
boundaries do not contribute intervals. A small or discontinuous sample
is not sufficient to characterize the entire recording.

The public Arco CameraController uses sensor timestamp intervals to probe
cadence. This tool is an independently implemented offline adaptation to
Talkman's own existing log schema, and does not rely on Arco calibration or
camera register tables. The proposed Cityman 2x2 mode describes 2672x1872
at about 30 FPS, versus its full readout at about 20 FPS; those are reference
targets, not measured Talkman values. Talkman currently uses the Clark
sensor plugin and long-exposure wrapper with its own supported modes.
No Cityman mode or calibration is installed by this tool.

For real acceptance, compare a known existing Talkman capture session with
a separately qualified candidate of identical stream configuration and light.
Check a recorded video's actual frame timestamps too, along with image detail,
black level, exposure, autofocus and stability. Metadata cadence alone does
not establish sensor register mode, delivered video FPS or optical quality.
