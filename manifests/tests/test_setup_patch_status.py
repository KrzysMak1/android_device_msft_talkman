"""Offline integration checks for manifests/setup.sh's patch status contract."""

import os
import runpy
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest


SETUP = Path(__file__).resolve().parents[1] / "setup.sh"

# Never sync a real tree, run third-party patches, or access the network.
REPO_STUB = """#!/usr/bin/env bash
set -eu
case "$1" in
    init) printf '%s\\n' "repo: orchestration init"; mkdir -p .repo/manifests ;;
    sync)
        printf '%s\\n' "repo: orchestration sync"
        if [[ -n ${TALKMAN_TEST_DEVICE_GIT:-} ]]; then
            git clone -q --no-hardlinks --no-checkout -o gh "$TALKMAN_TEST_DEVICE_GIT" device/msft/talkman
            git -C device/msft/talkman checkout -q --detach "${TALKMAN_TEST_DEVICE_AT:?}"
        fi
        if [[ -n ${TALKMAN_TEST_KERNEL_GIT:-} ]]; then
            git clone -q --no-hardlinks --no-checkout -o gh "$TALKMAN_TEST_KERNEL_GIT" kernel/mmo/msm8994
            git -C kernel/mmo/msm8994 checkout -q --detach "${TALKMAN_TEST_KERNEL_AT:?}"
        fi
        display=hardware/qcom-caf/msm8994/display
        if [[ -n ${TALKMAN_TEST_DISPLAY_GIT:-} ]]; then
            git clone -q --shared --no-checkout "$TALKMAN_TEST_DISPLAY_GIT" "$display"
            git -C "$display" checkout -q --detach 547dcd0bbe974a3f7540f134de592e6687674bec
        else
            # No real pinned donor available. The local stage must reject this fixture.
            mkdir -p "$display"
        fi
        native=frameworks/native
        if [[ -n ${TALKMAN_TEST_NATIVE_GIT:-} ]]; then
            mkdir -p "$native"
            cp -a "$(git -C "$TALKMAN_TEST_NATIVE_GIT" rev-parse --absolute-git-dir)" "$native/.git"
            rm -f "$native/.git/index"  # index in this temporary checkout only
            git -C "$native" sparse-checkout set cmds/installd
            git -C "$native" read-tree -mu 2366c0f273df2d37a667e96c1c267d3459bf4568
            git -C "$native" checkout -q --detach 2366c0f273df2d37a667e96c1c267d3459bf4568
        fi
        audio=hardware/qcom/audio
        if [[ -n ${TALKMAN_TEST_AUDIO_GIT:-} ]]; then
            git clone -q --shared --no-checkout "$TALKMAN_TEST_AUDIO_GIT" "$audio"
            git -C "$audio" checkout -q --detach e54c7e978741afce8251acfd738696f48b3f9d68
        fi
        interfaces=hardware/interfaces
        if [[ -n ${TALKMAN_TEST_INTERFACES_GIT:-} ]]; then
            git clone -q --shared --no-checkout "$TALKMAN_TEST_INTERFACES_GIT" "$interfaces"
            git -C "$interfaces" sparse-checkout set audio/common/all-versions/default/service
            git -C "$interfaces" checkout -q --detach a0221f11248a924532444fc7de85d41998b9fe1e
        fi
        lineage_interfaces=hardware/lineage/interfaces
        if [[ -n ${TALKMAN_TEST_LINEAGE_INTERFACES_GIT:-} ]]; then
            git clone -q --shared --no-checkout "$TALKMAN_TEST_LINEAGE_INTERFACES_GIT" "$lineage_interfaces"
            git -C "$lineage_interfaces" sparse-checkout set light
            git -C "$lineage_interfaces" checkout -q --detach 17defbdde35213d2fe2cb64815b128b0b690b10f
        fi
        mkdir -p talkman-manifests/lineageos-24
        cp "$PATCH_STUB" talkman-manifests/lineageos-24/apply-patches.sh
        ;;
    *) exit 77 ;;
esac
"""
PATCH_STUB = """#!/usr/bin/env bash
set -eu
[[ "$PWD" == "$1" ]] || exit 78
printf '%s\\n' "$PATCH_OUT"
printf '%s\\n' "$PATCH_ERR" >&2
exit "$PATCH_RC"
"""


def fixture_env():
    # Keep baseline offline tests independent of inherited Git redirection.
    guard = runpy.run_path(str(SETUP.with_name("verify-patch-sources.py")))
    return {key: value for key, value in os.environ.items()
            if key not in guard["REDIRECT_GIT_ENV"]
            and not key.startswith(("GIT_CONFIG_KEY_", "GIT_CONFIG_VALUE_"))}


def stub_patch_source_guard(bootstrap):
    # Only the temporary copy is stubbed. Early environment validation still
    # runs real code; post-sync proof is tested by test_verify_patch_sources.py.
    checker = bootstrap / "verify-patch-sources.py"
    real = bootstrap / "verify-patch-sources-real.py"
    checker.rename(real)
    checker.write_text(
        'from pathlib import Path\n'
        'import os, runpy, sys\n'
        'if sys.argv[1:] == ["--check-environment"]:\n'
        '    runpy.run_path(str(Path(__file__).with_name("verify-patch-sources-real.py")), '
        'run_name="__main__")\n'
        'elif len(sys.argv) == 3 and sys.argv[1] == "--verify-bt-postimage":\n'
        '    if Path(sys.argv[2]).resolve() != Path.cwd():\n'
        '        sys.exit("Bluetooth postimage: unexpected orchestration fixture root")\n'
        '    if os.environ.get("BT_POSTIMAGE_STUB_FAIL") == "1":\n'
        '        sys.exit("Bluetooth postimage: orchestration refusal")\n'
        '    print("Bluetooth postimage: orchestration stub", flush=True)\n'
        'else:\n'
        '    if len(sys.argv) != 2 or Path(sys.argv[1]).resolve() != Path.cwd():\n'
        '        sys.exit("patch-sources: unexpected orchestration fixture root")\n'
        '    if not Path("talkman-manifests/lineageos-24/apply-patches.sh").is_file():\n'
        '        sys.exit("patch-sources: orchestration fixture has no stub patcher")\n'
        '    if os.environ.get("PATCH_SOURCE_STUB_FAIL") == "1":\n'
        '        sys.exit("patch-sources: orchestration refusal")\n'
        '    print("patch-sources: orchestration stub", flush=True)\n')


class SetupPatchStatusTest(unittest.TestCase):
    def run_setup(self, stdout="", stderr="", code=0, latest=False, stub_gcc=True,
                  guard_fail=False, bt_fail=False, stub_local=False, thermal_fail=False,
                  health=False, health_fail=False, power=False, power_fail=False,
                  extra_flags=(), no_sync=False):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            repo, patcher = root / "repo", root / "patcher-stub"
            for name, script in ((repo, REPO_STUB), (patcher, PATCH_STUB)):
                name.write_text(script)
                name.chmod(0o755)
            env = dict(fixture_env(), PATH=d + os.pathsep + os.environ["PATH"],
                       PATCH_STUB=str(patcher), PATCH_OUT=stdout, PATCH_ERR=stderr,
                       PATCH_RC=str(code), TALKMAN_NO_SYNC="1" if no_sync else "",
                       PATCH_SOURCE_STUB_FAIL="1" if guard_fail else "0",
                       BT_POSTIMAGE_STUB_FAIL="1" if bt_fail else "0")
            bootstrap = root / "bootstrap"
            shutil.copytree(SETUP.parent, bootstrap)
            stub_patch_source_guard(bootstrap)
            # This fixture checks orchestration, not the separate exact vendor proof.
            if stub_gcc:
                (bootstrap / "verify-kernel-gcc-restore.sh").write_text(
                    '#!/bin/bash\nset -eu\nprintf "%s\\n" "gcc-restore: orchestration stub"\n')
            # The optional thermal helper has its own exact-source Git fixture.
            (bootstrap / "apply-optional-thermal-query.py").write_text(
                'import sys\n'
                'print("optional-thermal-query: orchestration stub", flush=True)\n'
                f'sys.exit({1 if thermal_fail else 0})\n')
            # Explicitly opt-in health stage; exact Git fixture is separate.
            (bootstrap / "apply-health-hidl21-stats.py").write_text(
                'import sys\n'
                'print("health-hidl21-stats: orchestration stub", flush=True)\n'
                f'sys.exit({1 if health_fail else 0})\n')
            # Explicitly opt-in QTI source-result stage; its Git fixture is separate.
            (bootstrap / "apply-power-headroom-result.py").write_text(
                'import sys\n'
                'from pathlib import Path\n'
                'assert sys.argv[1:] == [str(Path.cwd() / "vendor/qcom/opensource/power")]\n'
                'print("power-headroom-result: orchestration stub", flush=True)\n'
                f'sys.exit({1 if power_fail else 0})\n')
            if stub_local:
                # The orchestration-only case never touches proprietary projects.
                for helper in ("apply-vsync-poll.py", "apply-installd-copy-fallback.py",
                               "apply-audio-gain-cal.py", "apply-audio-hwdep-close.py",
                               "apply-audio-optional-hidl.py", "apply-rgb-static-trigger.py"):
                    (bootstrap / helper).write_text("print('completed " + helper + "')\n")
            args = [str(bootstrap / "setup.sh"), str(root / "tree with spaces")]
            if latest:
                args.append("--latest")
            if health:
                args.append("--health-hidl21-stats")
            if power:
                args.append("--power-headroom-result")
            args.extend(extra_flags)
            return subprocess.run(args,
                                  env=env, text=True, capture_output=True, timeout=10)

    def test_pinned_success_and_intentional_skip(self):
        for status in ("OK    ", "DONE  "):
            with self.subTest(status=status):
                report = "SKIP  prj/0001.patch\n" + status + "prj/0002.patch"
                result = self.run_setup(report)
                if os.environ.get("TALKMAN_TEST_DISPLAY_GIT"):
                    self.assertIn("vsync-poll: applied", result.stdout)
                    if not os.environ.get("TALKMAN_TEST_NATIVE_GIT"):
                        self.assertNotEqual(result.returncode, 0)
                        self.assertIn("installd-copy-fallback:", result.stderr)
                    elif os.environ.get("TALKMAN_TEST_AUDIO_GIT"):
                        if os.environ.get("TALKMAN_TEST_INTERFACES_GIT"):
                            self.assertIn("audio-optional-hidl: applied", result.stdout)
                            if os.environ.get("TALKMAN_TEST_LINEAGE_INTERFACES_GIT"):
                                self.assertEqual(result.returncode, 0, result.stderr)
                                self.assertIn("rgb-static-trigger: applied", result.stdout)
                            else:
                                self.assertNotEqual(result.returncode, 0)
                                self.assertIn("rgb-static-trigger:", result.stderr)
                        else:
                            self.assertNotEqual(result.returncode, 0)
                            self.assertIn("audio-optional-hidl:", result.stderr)
                        self.assertIn("installd-copy-fallback: applied", result.stdout)
                        self.assertIn("audio-gain-cal: applied", result.stdout)
                        self.assertIn("audio-hwdep-close: applied", result.stdout)
                    else:
                        self.assertNotEqual(result.returncode, 0)
                        self.assertIn("audio-gain-cal:", result.stderr)
                else:
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("vsync-poll:", result.stderr)
                self.assertIn(report, result.stdout)
                self.assertIn("gcc-restore: orchestration stub", result.stdout)
                self.assertIn("Bluetooth postimage: orchestration stub", result.stdout)
                lines = result.stdout.splitlines()
                self.assertLess(lines.index("repo: orchestration sync"),
                                lines.index("patch-sources: orchestration stub"))
                self.assertLess(lines.index("patch-sources: orchestration stub"),
                                lines.index(status + "prj/0002.patch"))
                self.assertLess(lines.index(status + "prj/0002.patch"),
                                lines.index("gcc-restore: orchestration stub"))
                self.assertLess(lines.index("gcc-restore: orchestration stub"),
                                lines.index("Bluetooth postimage: orchestration stub"))

    def test_patch_source_refusal_stops_before_patcher(self):
        report = "OK    prj/0001.patch"
        result = self.run_setup(report, guard_fail=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("repo: orchestration sync", result.stdout)
        self.assertIn("patch-sources: orchestration refusal", result.stderr)
        self.assertNotIn(report, result.stdout)
        self.assertNotIn("gcc-restore: orchestration stub", result.stdout)

    def test_latest_does_not_invoke_pinned_check(self):
        result = self.run_setup("OK    prj/0001.patch", latest=True)
        self.assertIn("--latest vendor/lineage GCC restore postimage is not verified", result.stderr)
        self.assertNotIn("gcc-restore: orchestration stub", result.stdout)
        self.assertIn("--latest Bluetooth old-filter postimage is not verified", result.stderr)
        self.assertNotIn("Bluetooth postimage: orchestration stub", result.stdout)

    def test_pinned_bluetooth_postimage_failure_stops_local_stages(self):
        result = self.run_setup("OK    prj/0001.patch", bt_fail=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Bluetooth postimage: orchestration refusal", result.stderr)
        self.assertNotIn("vsync-poll:", result.stderr)
        self.assertNotIn("vsync-poll: applied", result.stdout)

    def test_pinned_check_requires_vendor_postimages(self):
        result = self.run_setup("OK    prj/0001.patch", stub_gcc=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("pinned R1 vendor/lineage GCC restore postimage mismatch", result.stderr)
        self.assertNotIn("vsync-poll:", result.stderr)

    def test_optional_thermal_stage_follows_existing_local_stages(self):
        for latest in (False, True):
            with self.subTest(latest=latest):
                result = self.run_setup("OK    prj/0001.patch", latest=latest, stub_local=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                lines = result.stdout.splitlines()
                self.assertLess(lines.index("completed apply-rgb-static-trigger.py"),
                                lines.index("optional-thermal-query: orchestration stub"))

    def test_optional_thermal_refusal_stops_setup(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, thermal_fail=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("optional-thermal-query: orchestration stub", result.stdout)

    def test_health_hidl21_stats_only_on_explicit_opt_in(self):
        for latest in (False, True):
            with self.subTest(latest=latest):
                baseline = self.run_setup("OK    prj/0001.patch", latest=latest, stub_local=True)
                self.assertEqual(baseline.returncode, 0, baseline.stderr)
                self.assertNotIn("health-hidl21-stats: orchestration stub", baseline.stdout)
                opted = self.run_setup("OK    prj/0001.patch", latest=latest, stub_local=True,
                                       health=True)
                self.assertEqual(opted.returncode, 0, opted.stderr)
                lines = opted.stdout.splitlines()
                self.assertLess(lines.index("optional-thermal-query: orchestration stub"),
                                lines.index("health-hidl21-stats: orchestration stub"))

    def test_health_hidl21_stats_refusal_stops_setup(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, health=True,
                                health_fail=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("health-hidl21-stats: orchestration stub", result.stdout)

    def test_health_opt_in_no_sync_never_applies(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, health=True,
                                no_sync=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("repo: orchestration sync", result.stdout)
        self.assertNotIn("health-hidl21-stats: orchestration stub", result.stdout)

    def test_health_opt_in_does_not_run_after_thermal_failure(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, health=True,
                                thermal_fail=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn("health-hidl21-stats: orchestration stub", result.stdout)

    def test_duplicate_health_flag_is_rejected_before_repo(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, health=True,
                                extra_flags=("--health-hidl21-stats",))
        self.assertEqual(result.returncode, 2)
        self.assertIn("duplicate --health-hidl21-stats", result.stderr)
        self.assertNotIn("repo: orchestration", result.stdout)

    def test_power_headroom_result_only_on_explicit_opt_in(self):
        for latest in (False, True):
            with self.subTest(latest=latest):
                baseline = self.run_setup("OK    prj/0001.patch", latest=latest, stub_local=True,
                                          health=True)
                self.assertEqual(baseline.returncode, 0, baseline.stderr)
                self.assertNotIn("power-headroom-result: orchestration stub", baseline.stdout)
                opted = self.run_setup("OK    prj/0001.patch", latest=latest, stub_local=True,
                                       health=True, power=True)
                self.assertEqual(opted.returncode, 0, opted.stderr)
                lines = opted.stdout.splitlines()
                self.assertLess(lines.index("health-hidl21-stats: orchestration stub"),
                                lines.index("power-headroom-result: orchestration stub"))

    def test_power_headroom_result_refusal_stops_setup(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, power=True,
                                power_fail=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("power-headroom-result: orchestration stub", result.stdout)

    def test_power_opt_in_no_sync_never_applies(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, power=True,
                                no_sync=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("repo: orchestration sync", result.stdout)
        self.assertNotIn("power-headroom-result: orchestration stub", result.stdout)

    def test_power_opt_in_does_not_run_after_health_failure(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, health=True,
                                health_fail=True, power=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn("power-headroom-result: orchestration stub", result.stdout)

    def test_duplicate_power_flag_is_rejected_before_repo(self):
        result = self.run_setup("OK    prj/0001.patch", stub_local=True, power=True,
                                extra_flags=("--power-headroom-result",))
        self.assertEqual(result.returncode, 2)
        self.assertIn("duplicate --power-headroom-result", result.stderr)
        self.assertNotIn("repo: orchestration", result.stdout)

    def test_failure_even_if_followed_by_ok(self):
        report = "FAIL  prj/0001.patch\nOK    prj/0002.patch"
        result = self.run_setup(report)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(report, result.stdout)
        self.assertIn("patcher reported FAIL", result.stderr)

    def test_submodule_failure_even_on_stderr(self):
        result = self.run_setup("DONE  prj/0001.patch", "FAIL  packages/apps/PhhIms submodules")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("PhhIms submodules", result.stdout)

    def test_nonzero_process_status_is_preserved(self):
        result = self.run_setup("OK    prj/0001.patch", code=19)
        self.assertEqual(result.returncode, 19)
        self.assertIn("OK    prj/0001.patch", result.stdout)

    def test_empty_unknown_and_skip_only_reports_are_not_success(self):
        for report in ("", "noise", "SKIP  prj/0001.patch",
                       "OK    packages/apps/PhhIms submodules"):
            with self.subTest(report=report):
                result = self.run_setup(report)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("no successful or already-applied patch", result.stderr)


if __name__ == "__main__":
    unittest.main()
