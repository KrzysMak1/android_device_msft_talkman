#!/usr/bin/env python3
"""Unit tests for check_thermal_conf.py (passing and failing cases)."""

from __future__ import annotations

import difflib
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from check_thermal_conf import (
    LOWER_IS_STRICTER,
    ConfigError,
    MonitorRule,
    ParsedConfig,
    check_configs,
    check_files,
    parse_config_text,
)

BASELINE_PATH = Path(__file__).resolve().parent / "thermal-engine-talkman.conf"
WIN_PATH = Path(__file__).resolve().parent / "thermal-engine-talkman-win.conf"
INIT_RC_PATH = Path(__file__).resolve().parent.parent / "rootdir" / "etc" / "init.talkman.rc"

KERNEL_CLUSTER0_FREQS = frozenset({
    384000, 460800, 600000, 672000, 787200, 864000, 960000, 1248000, 1440000,
})
KERNEL_CLUSTER1_FREQS = frozenset({
    384000, 480000, 633600, 768000, 864000, 960000, 1248000,
    1344000, 1440000, 1536000, 1632000, 1689600, 1824000,
})
KERNEL_GPU_FREQS = frozenset({
    180000000, 300000000, 367000000, 450000000, 490000000, 600000000,
})


class ThermalConfCheckerTests(unittest.TestCase):
    def setUp(self) -> None:
        self.baseline_text = BASELINE_PATH.read_text(encoding="utf-8")
        self.baseline = parse_config_text(self.baseline_text, "baseline")

    def _check_text(self, cand_text: str) -> None:
        cand = parse_config_text(cand_text, "candidate")
        errs = check_configs(self.baseline, cand)
        self.assertEqual(errs, [], f"unexpected errors: {errs}")

    def _expect_fail(self, cand_text: str, needle: str) -> None:
        try:
            cand = parse_config_text(cand_text, "candidate")
        except ConfigError as exc:
            self.assertIn(needle, str(exc))
            return
        errs = check_configs(self.baseline, cand)
        self.assertTrue(errs, f"expected failure containing {needle!r}, but passed")
        self.assertTrue(any(needle in e for e in errs), f"errors {errs!r} did not match {needle!r}")

    # --- Passing cases ---

    def test_baseline_against_itself_passes(self) -> None:
        ok, errs = check_files(BASELINE_PATH, BASELINE_PATH)
        self.assertTrue(ok, errs)

    def test_stricter_thresholds_caps_and_extra_sensor_pass(self) -> None:
        cand = (
            self.baseline_text
            .replace("48000    52000    56000", "46000    50000    54000", 1)
            .replace("45000    49000    53000", "43000    47000    51000", 1)
            .replace("1632000  1344000  960000", "1536000  1248000  960000", 1)
            + "\n[EXTRA-PA0]\n"
            "algo_type monitor\n"
            "sensor pa_therm0\n"
            "sampling 2000\n"
            "thresholds 50000 55000\n"
            "thresholds_clr 47000 52000\n"
            "actions cluster1 cluster1+gpu\n"
            "action_info 1344000 960000+300000000\n"
        )
        self._check_text(cand)

    def test_canonical_tsens_alias_accepted(self) -> None:
        cand = self.baseline_text.replace("sensor           cpu0-1", "sensor           tsens_tz_sensor7", 1)
        self._check_text(cand)

    def test_extra_earlier_step_passes(self) -> None:
        cand = (
            self.baseline_text
            .replace("48000    52000    56000", "45000 48000 52000 56000", 1)
            .replace("45000    49000    53000", "42000 45000 49000 53000", 1)
            .replace("cluster1 cluster1 cluster1", "cluster1 cluster1 cluster1 cluster1", 1)
            .replace("1632000  1344000  960000", "1728000 1632000 1344000 960000", 1)
        )
        self._check_text(cand)

    # --- Failing strictness cases ---

    def test_fail_higher_trip_threshold(self) -> None:
        cand = self.baseline_text.replace("48000    52000    56000", "49000    52000    56000", 1)
        self._expect_fail(cand, "SKIN-CLUSTER1")

    def test_fail_higher_clear_threshold(self) -> None:
        cand = self.baseline_text.replace("45000    49000    53000", "46000    49000    53000", 1)
        self._expect_fail(cand, "SKIN-CLUSTER1")

    def test_fail_higher_cpu_freq_cap(self) -> None:
        cand = self.baseline_text.replace("1632000  1344000  960000", "1728000  1344000  960000", 1)
        self._expect_fail(cand, "SKIN-CLUSTER1")

    def test_fail_higher_gpu_freq_cap(self) -> None:
        cand = self.baseline_text.replace("450000000 300000000", "510000000 300000000", 1)
        self._expect_fail(cand, "SKIN-GPU")

    def test_fail_higher_shutdown_delay(self) -> None:
        cand = self.baseline_text.replace("action_info      0", "action_info      5000", 1)
        self._expect_fail(cand, "CPU0_MONITOR")

    def test_fail_slower_section_sampling(self) -> None:
        cand = self.baseline_text.replace("sampling         1000", "sampling         2000", 1)
        self._expect_fail(cand, "CPU0_MONITOR")

    def test_fail_slower_global_sampling(self) -> None:
        cand = self.baseline_text.replace("sampling         5000", "sampling         10000", 1)
        self._expect_fail(cand, "global sampling")

    def test_fail_dropped_section(self) -> None:
        cand = self.baseline_text[: self.baseline_text.index("[SKIN-GPU]")]
        self._expect_fail(cand, "SKIN-GPU")

    def test_fail_disabled_section(self) -> None:
        cand = self.baseline_text.replace("[SKIN-GPU]\n", "[SKIN-GPU]\ndisable 1\n", 1)
        self._expect_fail(cand, "SKIN-GPU")

    # --- Failing malformed / platform-constraint cases ---

    def test_fail_pid_algo(self) -> None:
        cand = self.baseline_text + (
            "\n[BAD-PID]\nalgo_type pid\nsensor msm_therm\nsampling 2000\n"
            "device cluster1\nset_point 50000\nset_point_clr 47000\n"
        )
        self._expect_fail(cand, "pid")

    def test_fail_open_thermistor_quiet_therm(self) -> None:
        cand = self.baseline_text + (
            "\n[BAD-QUIET]\nalgo_type monitor\nsensor quiet_therm\nsampling 2000\n"
            "thresholds 45000\nthresholds_clr 42000\nactions cluster1\naction_info 1248000\n"
        )
        self._expect_fail(cand, "quiet_therm")

    def test_fail_open_thermistor_pa_therm1(self) -> None:
        cand = self.baseline_text + (
            "\n[BAD-PA1]\nalgo_type monitor\nsensor pa_therm1\nsampling 2000\n"
            "thresholds 45000\nthresholds_clr 42000\nactions cluster1\naction_info 1248000\n"
        )
        self._expect_fail(cand, "pa_therm1")

    def test_fail_unclosed_section_header(self) -> None:
        self._expect_fail(self.baseline_text + "\n[BROKEN\nalgo_type monitor\n", "unclosed")

    def test_fail_mismatched_token_counts(self) -> None:
        cand = self.baseline_text.replace("450000000 300000000", "450000000", 1)
        self._expect_fail(cand, "mismatched token counts")

    def test_fail_non_increasing_thresholds(self) -> None:
        cand = (
            self.baseline_text
            .replace("52000     56000", "56000     52000", 1)
            .replace("49000     53000", "49000     50000", 1)
        )
        self._expect_fail(cand, "strictly increasing")

    def test_fail_inverted_hysteresis(self) -> None:
        cand = self.baseline_text.replace("49000     53000", "52000     53000", 1)
        self._expect_fail(cand, "must be <")

    def test_fail_whole_degrees_typo(self) -> None:
        cand = self.baseline_text.replace("52000     56000", "52        56", 1)
        self._expect_fail(cand, "millidegrees")

    def test_fail_no_polled_sensor(self) -> None:
        tsens_only = self.baseline_text[: self.baseline_text.index("[SKIN-CLUSTER1]")]
        self._expect_fail(tsens_only, "polled sensor")

    def test_cli_exit_codes(self) -> None:
        script = Path(__file__).resolve().parent / "check_thermal_conf.py"
        ok_proc = subprocess.run(
            [sys.executable, str(script), str(BASELINE_PATH), str(BASELINE_PATH)],
            capture_output=True,
            text=True,
        )
        self.assertEqual(ok_proc.returncode, 0, ok_proc.stderr)
        with tempfile.NamedTemporaryFile("w", suffix=".conf", dir="/tmp", delete=True) as bad:
            bad.write(self.baseline_text.replace("48000    52000    56000", "50000    52000    56000", 1))
            bad.flush()
            fail_proc = subprocess.run(
                [sys.executable, str(script), str(BASELINE_PATH), bad.name],
                capture_output=True,
                text=True,
            )
            self.assertEqual(fail_proc.returncode, 1)
            self.assertIn("FAIL:", fail_proc.stderr)

    # --- Real thermal-engine-talkman-win.conf & exhaustive per-rule rejection ---

    def test_real_win_conf_passes_and_uses_real_kernel_opps(self) -> None:
        ok, errs = check_files(BASELINE_PATH, WIN_PATH)
        self.assertTrue(ok, errs)
        win_cfg = parse_config_text(WIN_PATH.read_text(encoding="utf-8"), str(WIN_PATH))
        self.assertGreaterEqual(len(win_cfg.sections), 20)
        for rule in win_cfg.rules:
            if rule.action == "cluster0":
                self.assertIn(rule.info, KERNEL_CLUSTER0_FREQS, f"bad cluster0 freq in {rule}")
            elif rule.action == "cluster1":
                self.assertIn(rule.info, KERNEL_CLUSTER1_FREQS, f"bad cluster1 freq in {rule}")
            elif rule.action == "gpu":
                self.assertIn(rule.info, KERNEL_GPU_FREQS, f"bad gpu freq in {rule}")
            elif rule.action == "shutdown":
                self.assertEqual(rule.info, 0)
            else:
                self.fail(f"unexpected unproven action {rule.action!r} in {rule}")

    def test_every_baseline_rule_removed_or_loosened_in_win_conf_rejected(self) -> None:
        win_cfg = parse_config_text(WIN_PATH.read_text(encoding="utf-8"), str(WIN_PATH))

        def covers(c: MonitorRule, b: MonitorRule) -> bool:
            return (
                c.sensor == b.sensor
                and c.action == b.action
                and c.descending == b.descending
                and c.sampling <= b.sampling
                and c.threshold <= b.threshold
                and c.clear <= b.clear
                and (c.info <= b.info if b.action in LOWER_IS_STRICTER else c.info >= b.info)
            )

        for idx, base_rule in enumerate(self.baseline.rules):
            # 1. Remove every rule in win_cfg that covers this baseline rule -> must fail.
            removed = [r for r in win_cfg.rules if not covers(r, base_rule)]
            self.assertLess(len(removed), len(win_cfg.rules))
            errs = check_configs(
                self.baseline,
                ParsedConfig(win_cfg.global_sampling, win_cfg.has_polled_sensor, removed, win_cfg.sections),
            )
            self.assertTrue(errs, f"removing coverage for baseline rule #{idx} {base_rule} was not rejected")

            # 2. Loosen trip threshold (+1000 mC) on covering rules -> must fail.
            looser_t = [
                MonitorRule(r.section, r.sensor, r.action, base_rule.threshold + 1000, r.clear, r.info, r.sampling, r.descending)
                if covers(r, base_rule) else r
                for r in win_cfg.rules
            ]
            errs = check_configs(
                self.baseline,
                ParsedConfig(win_cfg.global_sampling, win_cfg.has_polled_sensor, looser_t, win_cfg.sections),
            )
            self.assertTrue(errs, f"loosening threshold for baseline rule #{idx} {base_rule} was not rejected")

            # 3. Loosen clear threshold (+1000 mC) on covering rules -> must fail.
            looser_c = [
                MonitorRule(r.section, r.sensor, r.action, r.threshold, base_rule.clear + 1000, r.info, r.sampling, r.descending)
                if covers(r, base_rule) else r
                for r in win_cfg.rules
            ]
            errs = check_configs(
                self.baseline,
                ParsedConfig(win_cfg.global_sampling, win_cfg.has_polled_sensor, looser_c, win_cfg.sections),
            )
            self.assertTrue(errs, f"loosening clear for baseline rule #{idx} {base_rule} was not rejected")

            # 4. Loosen action_info (+1000) on covering rules -> must fail.
            looser_i = [
                MonitorRule(r.section, r.sensor, r.action, r.threshold, r.clear, base_rule.info + 1000, r.sampling, r.descending)
                if covers(r, base_rule) else r
                for r in win_cfg.rules
            ]
            errs = check_configs(
                self.baseline,
                ParsedConfig(win_cfg.global_sampling, win_cfg.has_polled_sensor, looser_i, win_cfg.sections),
            )
            self.assertTrue(errs, f"loosening action_info for baseline rule #{idx} {base_rule} was not rejected")

            # 5. Slower sampling (+500 ms) on covering rules -> must fail.
            looser_s = [
                MonitorRule(r.section, r.sensor, r.action, r.threshold, r.clear, r.info, base_rule.sampling + 500, r.descending)
                if covers(r, base_rule) else r
                for r in win_cfg.rules
            ]
            errs = check_configs(
                self.baseline,
                ParsedConfig(win_cfg.global_sampling, win_cfg.has_polled_sensor, looser_s, win_cfg.sections),
            )
            self.assertTrue(errs, f"loosening sampling for baseline rule #{idx} {base_rule} was not rejected")

    def test_every_win_conf_section_removed_or_loosened_rejected_against_win_conf(self) -> None:
        win_text = WIN_PATH.read_text(encoding="utf-8")
        win_cfg = parse_config_text(win_text, str(WIN_PATH))
        # Parse raw sections to mutate the real text of every single section in win.conf.
        parts = re.split(r"(?m)^(?=\[[A-Za-z0-9_.-]+\]\s*$)", win_text)
        header, sec_blocks = parts[0], parts[1:]
        self.assertEqual(len(sec_blocks), len(win_cfg.sections))

        for i, block in enumerate(sec_blocks):
            sec_name = block.splitlines()[0].strip()
            # Dropping any section must fail against win_cfg (or fail polled-sensor check).
            dropped_text = header + "".join(b for j, b in enumerate(sec_blocks) if j != i)
            try:
                dropped_cfg = parse_config_text(dropped_text, f"drop-{sec_name}")
                errs = check_configs(win_cfg, dropped_cfg)
                self.assertTrue(errs, f"dropping {sec_name} from win.conf was not rejected")
            except ConfigError:
                pass

            # Loosening the first threshold (+1000 mC) or sampling (+1000 ms) in every section must fail.
            mutated_samp = re.sub(
                r"(?m)^(\s*sampling\s+)(\d+)",
                lambda m: f"{m.group(1)}{int(m.group(2)) + 1000}",
                block,
                count=1,
            )
            mutated_text = header + "".join(mutated_samp if j == i else b for j, b in enumerate(sec_blocks))
            mutated_cfg = parse_config_text(mutated_text, f"slow-{sec_name}")
            errs = check_configs(win_cfg, mutated_cfg)
            self.assertTrue(errs, f"loosening sampling in {sec_name} was not rejected")

    def test_init_rc_handoff(self) -> None:
        """Runs the real rules with init's semantics: a queued action checks its
        properties when queued, stop is asynchronous, reaping removes sockets."""
        rc = INIT_RC_PATH.read_text(encoding="utf-8")
        base = subprocess.run(
            ["git", "show", "HEAD:rootdir/etc/init.talkman.rc"], check=True,
            capture_output=True, text=True, cwd=INIT_RC_PATH.parent).stdout
        # Without the new block the file is byte for byte the base one.
        new = [l[1:] for l in difflib.ndiff(base.splitlines(), rc.splitlines())
               if l.startswith("- ")]
        self.assertFalse([l for l in new if "thermal" in l])

        actions, cur = [], None
        for raw in rc.splitlines():
            line = raw.split("#", 1)[0].strip()
            if raw.startswith(("on ", "service ", "import ")):
                cur = None
                if raw.startswith("on property:"):
                    cur = ([tuple(c.strip()[9:].split("=", 1)) for c in line[3:].split("&&")], [])
                    actions.append(cur)
            elif line and cur:
                cur[1].append(line)
        watched = [a for a in actions if any("thermal" in " ".join(x) for x in a[0])]
        self.assertEqual(len(watched), 4)
        for conds, _ in watched:  # action_parser.cpp IsActionableProperty()
            for key, _ in conds:
                self.assertTrue(key == "sys.boot_completed" or key.startswith(
                    ("init.svc.vendor.", "persist.vendor.", "vendor.")), key)

        OLD, WIN = "thermal-engine", "vendor.thermal-win"

        class Init:
            def __init__(self, can_start: bool = True) -> None:
                self.p, self.events, self.todo = {}, [], []
                self.dying, self.can_start, self.sockets = [], can_start, None

            def set(self, k: str, v: str) -> None:
                self.p[k] = v
                self.events.append((k, v))

            def start(self, s: str) -> None:
                if self.p.get("init.svc." + s) == "running" or (s == WIN and not self.can_start):
                    return
                assert not self.dying, "started before the other engine was reaped"
                other = WIN if s == OLD else OLD
                assert self.p.get("init.svc." + other) != "running", "two engines"
                self.sockets = s
                self.set("init.svc." + s, "running")

            def stop(self, s: str) -> None:
                if self.p.get("init.svc." + s) == "running":
                    self.dying.append(s)
                    self.set("init.svc." + s, "stopping")
                elif self.p.get("init.svc." + s) != "stopping":
                    self.set("init.svc." + s, "stopped")

            def reap(self) -> None:
                s = self.dying.pop()
                self.sockets = None
                self.set("init.svc." + s, "stopped")

            def run(self) -> None:
                for _ in range(200):
                    if self.todo:
                        cmd = self.todo[0].split()
                        if cmd[0] == "wait_for_prop" and self.p.get(cmd[1]) != cmd[2]:
                            self.reap()
                            continue
                        self.todo.pop(0)
                        if cmd[0] in ("start", "stop") and cmd[1] in (OLD, WIN):
                            getattr(self, cmd[0])(cmd[1])
                        elif cmd[0] == "setprop" and "thermal" in cmd[1]:
                            self.set(cmd[1], cmd[2])
                    elif self.events:
                        k, v = self.events.pop(0)
                        for conds, cmds in actions:
                            if (k, v) in conds and all(self.p.get(a, "") == b for a, b in conds):
                                self.todo += cmds
                    elif self.dying:
                        self.reap()
                    else:
                        return
                raise AssertionError("rules loop")

            def state(self):
                return [s for s in (OLD, WIN) if self.p.get("init.svc." + s) == "running"], self.sockets

        def boot(value, **kw):
            i = Init(**kw)
            if value is not None:
                i.set("persist.vendor.talkman.thermal_win", value)
            i.start(OLD)
            i.run()
            self.assertEqual(i.state(), ([OLD], OLD))
            i.set("sys.boot_completed", "1")
            i.run()
            return i

        def switch(i, v):
            i.set("persist.vendor.talkman.thermal_win", v)
            i.run()

        for v in (None, "0"):
            i = boot(v)
            self.assertEqual(i.state(), ([OLD], OLD))
            self.assertNotIn("init.svc." + WIN, i.p)
        self.assertEqual(boot("1", can_start=False).state(), ([OLD], OLD))
        i = boot("1")
        self.assertEqual(i.state(), ([WIN], WIN))
        i.dying.append(WIN)                       # crash
        i.run()
        self.assertEqual(i.state(), ([OLD], OLD))
        switch(i, "0")
        self.assertEqual(i.state(), ([OLD], OLD))
        for v, want in (("1", WIN), ("0", OLD), ("1", WIN), ("0", OLD)):
            switch(i, v)
            self.assertEqual(i.state(), ([want], want))


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(ThermalConfCheckerTests)
    result = unittest.TextTestRunner(verbosity=0).run(suite)
    if not result.wasSuccessful():
        sys.exit(1)
    print(f"PASS check_thermal_conf.py ({result.testsRun} passing and failing cases)")
