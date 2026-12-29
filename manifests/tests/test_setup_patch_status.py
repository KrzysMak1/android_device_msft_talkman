"""Offline integration checks for manifests/setup.sh's patch status contract."""

import os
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
    init) mkdir -p .repo/manifests ;;
    sync)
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


class SetupPatchStatusTest(unittest.TestCase):
    def run_setup(self, stdout="", stderr="", code=0, latest=False, stub_gcc=True):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            repo, patcher = root / "repo", root / "patcher-stub"
            for name, script in ((repo, REPO_STUB), (patcher, PATCH_STUB)):
                name.write_text(script)
                name.chmod(0o755)
            env = dict(os.environ, PATH=d + os.pathsep + os.environ["PATH"],
                       PATCH_STUB=str(patcher), PATCH_OUT=stdout, PATCH_ERR=stderr,
                       PATCH_RC=str(code), TALKMAN_NO_SYNC="")
            bootstrap = root / "bootstrap"
            shutil.copytree(SETUP.parent, bootstrap)
            # This fixture checks orchestration, not the separate exact vendor proof.
            if stub_gcc:
                (bootstrap / "verify-kernel-gcc-restore.sh").write_text(
                    '#!/bin/bash\nset -eu\nprintf "%s\\n" "gcc-restore: orchestration stub"\n')
            args = [str(bootstrap / "setup.sh"), str(root / "tree with spaces")]
            if latest:
                args.append("--latest")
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

    def test_latest_does_not_invoke_pinned_check(self):
        result = self.run_setup("OK    prj/0001.patch", latest=True)
        self.assertIn("--latest vendor/lineage GCC restore postimage is not verified", result.stderr)
        self.assertNotIn("gcc-restore: orchestration stub", result.stdout)

    def test_pinned_check_requires_vendor_postimages(self):
        result = self.run_setup("OK    prj/0001.patch", stub_gcc=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("pinned R1 vendor/lineage GCC restore postimage mismatch", result.stderr)
        self.assertNotIn("vsync-poll:", result.stderr)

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
