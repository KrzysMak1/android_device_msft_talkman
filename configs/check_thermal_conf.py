#!/usr/bin/env python3
"""Host checker for Talkman thermal-engine configurations.

Parses a baseline config (e.g. device/configs/thermal-engine-talkman.conf) and
a candidate config (e.g. a future thermal-engine-talkman-win.conf) and fails
non-zero if:
  - either file is malformed (syntax, missing/duplicate keys, mismatched token
    counts, non-monotonic thresholds, inverted hysteresis, whole-degree typos,
    unsupported/open sensors, unsupported algo_type pid, or missing polled
    sensor heartbeat); or
  - ANY limit in the candidate config is looser than the baseline config
    (higher trip threshold, higher clear threshold, higher freq/LCD/shutdown-
    delay limit, lower mitigation level, slower sampling, or dropped/disabled
    protection).
"""

from __future__ import annotations

import dataclasses
import re
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

MAX_CONFIG_BYTES = 65536
MIN_TEMP_MC = -40000
MAX_TEMP_MC = 150000
MAX_SAMPLING_MS = 60000

SECTION_NAME_RE = re.compile(r"^[A-Za-z0-9_.-]+$")

# Usable Talkman (RM-1104 / MSM8992) sensors mapped to canonical names.
# Excludes open thermistors (quiet_therm, pa_therm1 -> -40 C on RM-1104) and
# absent sensors (xo_therm, xo_batt, tsens_tz_sensor6, tsens_tz_sensor8).
CANONICAL_SENSORS: Dict[str, str] = {
    "tsens_tz_sensor0": "tsens_tz_sensor0",
    "tsens_tz_sensor1": "tsens_tz_sensor1",
    "tsens_tz_sensor2": "pop_mem",
    "pop_mem": "pop_mem",
    "tsens_tz_sensor3": "tsens_tz_sensor3",
    "tsens_tz_sensor4": "tsens_tz_sensor4",
    "tsens_tz_sensor5": "tsens_tz_sensor5",
    "tsens_tz_sensor7": "cpu0-1",
    "cpu0-1": "cpu0-1",
    "tsens_tz_sensor9": "cpu2",
    "cpu2": "cpu2",
    "tsens_tz_sensor10": "cpu3",
    "cpu3": "cpu3",
    "tsens_tz_sensor11": "tsens_tz_sensor11",
    "tsens_tz_sensor12": "gpu",
    "gpu": "gpu",
    "tsens_tz_sensor13": "cpu4",
    "cpu4": "cpu4",
    "tsens_tz_sensor14": "cpu5",
    "cpu5": "cpu5",
    "pm8994_tz": "pm8994_tz",
    "msm_therm": "msm_therm",
    "emmc_therm": "emmc_therm",
    "pa_therm0": "pa_therm0",
    "battery": "battery",
    "bms": "bms",
}

POLLED_SENSORS = frozenset({"msm_therm", "emmc_therm", "pa_therm0", "battery", "bms"})

LOWER_IS_STRICTER = frozenset({
    "shutdown", "cluster0", "cluster1",
    "cpu0", "cpu1", "cpu2", "cpu3", "cpu4", "cpu5",
    "gpu", "lcd",
})

HIGHER_IS_STRICTER = frozenset({
    "battery", "wireless", "modem", "fusion", "camera", "camcorder",
    "wlan", "mdp", "venus", "vdd_restriction", "vdd_dig_swmode",
    "hotplug_0", "hotplug_1", "hotplug_2", "hotplug_3", "hotplug_4", "hotplug_5",
})

INFO_ONLY_ACTIONS = frozenset({"report", "none"})
ALL_ACTIONS = LOWER_IS_STRICTER | HIGHER_IS_STRICTER | INFO_ONLY_ACTIONS

MONITOR_KEYS = frozenset({
    "algo_type", "sensor", "sampling", "thresholds", "thresholds_clr",
    "actions", "action_info", "descending", "disable", "override",
})
SS_KEYS = frozenset({
    "algo_type", "sensor", "sampling", "device", "set_point", "set_point_clr",
    "time_constant", "disable", "override",
})


@dataclasses.dataclass(frozen=True)
class MonitorRule:
    section: str
    sensor: str
    action: str
    threshold: int
    clear: int
    info: int
    sampling: int
    descending: bool


@dataclasses.dataclass
class ParsedConfig:
    global_sampling: int
    has_polled_sensor: bool
    rules: List[MonitorRule]
    sections: List[str]


class ConfigError(ValueError):
    pass


def _parse_int(token: str, ctx: str) -> int:
    if not re.fullmatch(r"-?[0-9]+", token):
        raise ConfigError(f"{ctx}: expected integer, got {token!r}")
    return int(token, 10)


def _check_temp_mc(val: int, ctx: str) -> None:
    if val < MIN_TEMP_MC or val > MAX_TEMP_MC:
        raise ConfigError(f"{ctx}: temperature {val} mC outside [{MIN_TEMP_MC}, {MAX_TEMP_MC}]")
    if 0 < val < 1000:
        raise ConfigError(
            f"{ctx}: temperature {val} looks like whole degrees C; thermal-engine expects millidegrees"
        )


def _parse_flag(val: str, ctx: str) -> bool:
    if val == "":
        return True
    if val == "1":
        return True
    if val == "0":
        return False
    raise ConfigError(f"{ctx}: invalid boolean flag value {val!r}")


def parse_config_text(text: str, label: str = "<config>") -> ParsedConfig:
    if not text:
        raise ConfigError(f"{label}: config is empty")
    if "\x00" in text:
        raise ConfigError(f"{label}: config contains NUL byte")
    if len(text.encode("utf-8")) > MAX_CONFIG_BYTES:
        raise ConfigError(f"{label}: config exceeds {MAX_CONFIG_BYTES} bytes")

    global_sampling = 0
    has_polled = False
    rules: List[MonitorRule] = []
    sections: List[str] = []
    seen_sections = set()

    cur_section: Optional[str] = None
    cur_kv: Dict[str, str] = {}

    def finalize(sec_name: str, kv: Dict[str, str]) -> None:
        nonlocal has_polled
        ctx = f"{label}: [{sec_name}]"
        if not kv:
            raise ConfigError(f"{ctx}: empty section")
        if "algo_type" not in kv:
            raise ConfigError(f"{ctx}: missing algo_type")
        algo = kv["algo_type"]
        if algo == "pid":
            raise ConfigError(f"{ctx}: algo_type 'pid' is rejected on talkman")
        if algo not in ("monitor", "ss"):
            raise ConfigError(f"{ctx}: unsupported algo_type {algo!r}")

        if "sensor" not in kv:
            raise ConfigError(f"{ctx}: missing sensor")
        raw_sensor = kv["sensor"]
        sensor = CANONICAL_SENSORS.get(raw_sensor)
        if sensor is None:
            raise ConfigError(f"{ctx}: unsupported or open sensor {raw_sensor!r}")

        sampling = global_sampling
        if "sampling" in kv:
            sampling = _parse_int(kv["sampling"], f"{ctx} sampling")
        if sampling <= 0 or sampling > MAX_SAMPLING_MS:
            raise ConfigError(f"{ctx}: invalid effective sampling {sampling} ms")

        disabled = _parse_flag(kv["disable"], f"{ctx} disable") if "disable" in kv else False

        if algo == "ss":
            unknown = set(kv) - SS_KEYS
            if unknown:
                raise ConfigError(f"{ctx}: unknown ss key(s): {sorted(unknown)}")
            for req in ("device", "set_point", "set_point_clr"):
                if req not in kv:
                    raise ConfigError(f"{ctx}: missing ss key {req!r}")
            if kv["device"] not in ALL_ACTIONS:
                raise ConfigError(f"{ctx}: invalid ss device {kv['device']!r}")
            sp = _parse_int(kv["set_point"], f"{ctx} set_point")
            clr = _parse_int(kv["set_point_clr"], f"{ctx} set_point_clr")
            _check_temp_mc(sp, f"{ctx} set_point")
            _check_temp_mc(clr, f"{ctx} set_point_clr")
            if clr >= sp:
                raise ConfigError(f"{ctx}: set_point_clr ({clr}) must be < set_point ({sp})")
            if not disabled and sensor in POLLED_SENSORS:
                has_polled = True
            return

        unknown = set(kv) - MONITOR_KEYS
        if unknown:
            raise ConfigError(f"{ctx}: unknown monitor key(s): {sorted(unknown)}")

        descending = (
            _parse_flag(kv["descending"], f"{ctx} descending") if "descending" in kv else False
        )
        for req in ("thresholds", "thresholds_clr", "actions", "action_info"):
            if req not in kv:
                raise ConfigError(f"{ctx}: missing monitor key {req!r}")

        t_toks = kv["thresholds"].split()
        c_toks = kv["thresholds_clr"].split()
        a_toks = kv["actions"].split()
        i_toks = kv["action_info"].split()
        if not t_toks or not (len(t_toks) == len(c_toks) == len(a_toks) == len(i_toks)):
            raise ConfigError(
                f"{ctx}: mismatched token counts (thresholds={len(t_toks)}, "
                f"thresholds_clr={len(c_toks)}, actions={len(a_toks)}, action_info={len(i_toks)})"
            )

        ts: List[int] = []
        cs: List[int] = []
        for idx in range(len(t_toks)):
            t_val = _parse_int(t_toks[idx], f"{ctx} thresholds[{idx}]")
            c_val = _parse_int(c_toks[idx], f"{ctx} thresholds_clr[{idx}]")
            _check_temp_mc(t_val, f"{ctx} thresholds[{idx}]")
            _check_temp_mc(c_val, f"{ctx} thresholds_clr[{idx}]")
            if not descending:
                if c_val >= t_val:
                    raise ConfigError(
                        f"{ctx}: step {idx} thresholds_clr ({c_val}) must be < thresholds ({t_val})"
                    )
                if idx > 0 and (t_val <= ts[-1] or c_val <= cs[-1]):
                    raise ConfigError(f"{ctx}: thresholds/thresholds_clr must be strictly increasing")
            else:
                if c_val <= t_val:
                    raise ConfigError(
                        f"{ctx}: descending step {idx} thresholds_clr ({c_val}) must be > thresholds ({t_val})"
                    )
                if idx > 0 and (t_val >= ts[-1] or c_val >= cs[-1]):
                    raise ConfigError(f"{ctx}: descending thresholds must be strictly decreasing")
            ts.append(t_val)
            cs.append(c_val)

            sub_actions = a_toks[idx].split("+")
            sub_infos = i_toks[idx].split("+")
            if len(sub_actions) != len(sub_infos):
                raise ConfigError(f"{ctx}: step {idx} mismatched '+' action/action_info count")
            for act, inf_tok in zip(sub_actions, sub_infos):
                if act not in ALL_ACTIONS:
                    raise ConfigError(f"{ctx}: invalid action {act!r}")
                inf = _parse_int(inf_tok, f"{ctx} action_info[{idx}]")
                if inf < 0:
                    raise ConfigError(f"{ctx}: negative action_info {inf}")
                if not disabled:
                    rules.append(
                        MonitorRule(
                            section=sec_name,
                            sensor=sensor,
                            action=act,
                            threshold=t_val,
                            clear=c_val,
                            info=inf,
                            sampling=sampling,
                            descending=descending,
                        )
                    )

        if not disabled and sensor in POLLED_SENSORS:
            has_polled = True

    for line_no, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("["):
            if not line.endswith("]"):
                raise ConfigError(f"{label}:{line_no}: unclosed section header")
            if cur_section is not None:
                finalize(cur_section, cur_kv)
            sec_name = line[1:-1].strip()
            if not SECTION_NAME_RE.fullmatch(sec_name):
                raise ConfigError(f"{label}:{line_no}: invalid section name {sec_name!r}")
            if sec_name in seen_sections:
                raise ConfigError(f"{label}:{line_no}: duplicate section [{sec_name}]")
            seen_sections.add(sec_name)
            sections.append(sec_name)
            cur_section = sec_name
            cur_kv = {}
        else:
            parts = line.split(None, 1)
            key = parts[0]
            val = parts[1].strip() if len(parts) > 1 else ""
            if cur_section is None:
                if key == "sampling":
                    global_sampling = _parse_int(val, f"{label}:{line_no} global sampling")
                    if global_sampling <= 0 or global_sampling > MAX_SAMPLING_MS:
                        raise ConfigError(f"{label}:{line_no}: invalid global sampling {global_sampling}")
                elif key == "charger_offset":
                    co = _parse_int(val, f"{label}:{line_no} charger_offset")
                    if co < 0:
                        raise ConfigError(f"{label}:{line_no}: negative charger_offset {co}")
                elif key == "debug":
                    pass
                else:
                    raise ConfigError(f"{label}:{line_no}: unknown global key {key!r}")
            else:
                if key in cur_kv:
                    raise ConfigError(
                        f"{label}:{line_no}: duplicate key {key!r} in [{cur_section}]"
                    )
                cur_kv[key] = val

    if cur_section is not None:
        finalize(cur_section, cur_kv)
    if not sections:
        raise ConfigError(f"{label}: config contains no sections")
    if not has_polled:
        raise ConfigError(f"{label}: no active polled sensor section (thermal-engine lockup risk)")

    return ParsedConfig(
        global_sampling=global_sampling,
        has_polled_sensor=has_polled,
        rules=rules,
        sections=sections,
    )


def _rule_covers(cand: MonitorRule, base: MonitorRule) -> bool:
    if (
        cand.sensor != base.sensor
        or cand.action != base.action
        or cand.descending != base.descending
    ):
        return False
    if cand.sampling > base.sampling:
        return False
    if not base.descending:
        if cand.threshold > base.threshold or cand.clear > base.clear:
            return False
    else:
        if cand.threshold < base.threshold or cand.clear < base.clear:
            return False
    if base.action in LOWER_IS_STRICTER:
        return cand.info <= base.info
    if base.action in HIGHER_IS_STRICTER:
        return cand.info >= base.info
    return True


def check_configs(baseline: ParsedConfig, candidate: ParsedConfig) -> List[str]:
    errors: List[str] = []
    if baseline.global_sampling > 0 and candidate.global_sampling > baseline.global_sampling:
        errors.append(
            f"global sampling {candidate.global_sampling} ms is slower than baseline "
            f"{baseline.global_sampling} ms"
        )
    for base_rule in baseline.rules:
        if base_rule.action in INFO_ONLY_ACTIONS:
            continue
        if not any(_rule_covers(c, base_rule) for c in candidate.rules):
            errors.append(
                f"baseline rule [{base_rule.section}] {base_rule.sensor}/{base_rule.action} "
                f"(thresh={base_rule.threshold}, clr={base_rule.clear}, info={base_rule.info}, "
                f"sampling={base_rule.sampling}ms) is loosened or missing in candidate"
            )
    return errors


def check_files(baseline_path: Path, candidate_path: Path) -> Tuple[bool, List[str]]:
    try:
        base_text = baseline_path.read_text(encoding="utf-8")
    except OSError as exc:
        return False, [f"cannot read baseline {baseline_path}: {exc}"]
    try:
        cand_text = candidate_path.read_text(encoding="utf-8")
    except OSError as exc:
        return False, [f"cannot read candidate {candidate_path}: {exc}"]

    try:
        base_cfg = parse_config_text(base_text, str(baseline_path))
        cand_cfg = parse_config_text(cand_text, str(candidate_path))
    except ConfigError as exc:
        return False, [str(exc)]

    errors = check_configs(base_cfg, cand_cfg)
    return (len(errors) == 0), errors


def main(argv: List[str]) -> int:
    if len(argv) != 3:
        sys.stderr.write(f"usage: {argv[0]} <baseline.conf> <candidate.conf>\n")
        return 2
    ok, errors = check_files(Path(argv[1]), Path(argv[2]))
    if not ok:
        for err in errors:
            sys.stderr.write(f"FAIL: {err}\n")
        return 1
    print(f"PASS: {argv[2]} is well-formed and at least as strict as {argv[1]}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
