# talkman_perf: before/after measurements

**Status: not yet run on a phone.** It was tested only against a fake `adb`.
Treat the first real run as a test of the tool: check that no number is `n/a`,
that the taps and swipes do what the comments say, and that `idle stop` reports
a snapshot taken at plug-in.

Needs Python 3 on the PC, `adb`, a userdebug build and `adb root`. Set the
screen lock to None (or unlock the phone first). Run from this folder.

    ./talkman_perf.py state                 # settings in effect now
    ./talkman_perf.py bench lzo             # 3 rounds, saved to results/lzo.json
    ./talkman_perf.py bench lz4
    ./talkman_perf.py compare lzo lz4
    ./talkman_perf.py -s SERIAL bench lzo   # if more than one device

`bench` takes a while per round: cold starts (Settings, dialer, camera,
browser), UI frames (shade, all apps, Settings scrolling), then up to 8 apps
opened twice to see which survived. It does not change tunables. It raises the
screen timeout and stay-on while running and puts them back; if adb drops, the
next run restores them. It force-stops the apps it tests (no data is cleared).
Do not touch the phone while it runs.

## Making a fair A/B

Keep these the same for A and B:

- battery level (say 50 to 80 %) and power source. Charging heats the phone;
  adb over Wi-Fi without the cable is best;
- starting temperature (`--cool-to`, default 40 C on `msm_therm`);
- airplane mode, Wi-Fi, SIM, installed apps, room temperature;
- time since boot: reboot after flashing and wait 10 minutes;
- 3 rounds or more (`--rounds 5` is better).

Change one thing at a time and use a new label for each configuration. Running
`bench` again with the same label adds rounds, so you can go A, B, A, B.

| Comparison | How | Look at |
| --- | --- | --- |
| zram lzo vs lz4 | change the build or boot setting, reboot, check `state` | apps alive, `allocstall`, `pgmajfault`, `pswpin/out`, zram bytes, cold starts |
| kernel -Os vs -O2 | flash each kernel, check `state` | cold starts, `ui` p90/p95 |
| power HAL fixes | install old and new build | `ui` p90/p95 and over 16.7 ms, cold starts, temperature, then standby |

## Reading `compare`

Each line shows the median of the rounds for A and B and the difference.

- `B better` / `B worse`: the ranges of the rounds do not overlap at all.
- `no clear difference`: they overlap. Do not claim anything.
- `too few rounds`: fewer than 3 on one side.

UI rounds also record the selected launcher/settings targets, swipe iteration
count and observed screen dimensions. UI comparisons keep the descriptive
numbers but withhold the verdict if any contributing round lacks this metadata
(including older result files) or the recorded workloads differ. Matching this
metadata is a necessary check, not proof of identical real device activity.

With many lines, one or two "better" or "worse" can be chance (with 3 rounds
per side, about 1 in 10 per line). Believe a result that repeats on a second
day or shows in related lines. Warnings about thermally limited rounds mean:
cool down and measure again. Check "Settings that differ": it should list only
what you meant to change.

## Overnight standby

The phone must be off the cable. Charge to 60 to 90 % (not full: the fuel gauge
resets its counter near the end of charging).

1. `./talkman_perf.py idle start night-radio --hours 8` with the cable in.
2. Unplug, press the power button to turn the screen off, leave it alone.
3. In the morning plug in and at once run `./talkman_perf.py idle stop`.

The phone takes the first snapshot about 35 s after unplugging and the last one
when power returns (it waits on the event log, with no timer and no wake lock
in between). If the report says the plug-in snapshot is missing, the current
shown is lower than the truth by the charge added before `stop`.

To test the modem suspicion (about 99 mA seen on 27.11, QMUX traffic without a
SIM), repeat the next night in airplane mode, Wi-Fi in the same state both
nights:

    ./talkman_perf.py idle start night-airplane --hours 8
    ./talkman_perf.py idle stop
    ./talkman_perf.py compare night-radio night-airplane

One night each is a hint, not proof. Run each three times (same label) and
`compare` gives a verdict. A large drop in mA together with far fewer events on
`qmuxd_port_wl_0` / `smdcntl0` supports the modem explanation.

For `compare`, standby current samples with a charging baseline, rising charge,
near-full gauge reset risk, or missing plug-in snapshot are excluded from the
mA verdict (including previously saved runs with these warnings). The raw
report and warnings are preserved; other standby metrics are not filtered by
this current-specific rule. The mA sample count may therefore differ from the
awake-percent sample count.

In the report: `mA` is the average from the coulomb counter; `awake %` is the
share of time not suspended (boot time minus monotonic time); wakeup sources
are the difference between the two snapshots. Runs under 1 hour are rough.

## Tests

    python3 -m unittest -v test_talkman_perf

No serial number, IMEI, account or network name is stored or printed.
`results/` is ignored by git.

Memory comparisons require the identical ordered, resolved app components in
every round and a successful, classified launch of every app on both passes.
Older results without first-pass validation, missing launch states, and
different app sets are retained on disk but excluded from memory verdicts.
Re-run matching workloads rather than interpreting unequal survival counts as
a zram improvement. A decreasing VM counter is omitted rather than interpreted
as a negative number of faults or stalls. Other benchmark comparisons are
unchanged. This is a measurement-quality fix, not a change to memory tunables.
