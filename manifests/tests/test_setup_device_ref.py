"""Project selection in setup.sh, using real local Git donors and an offline repo stub."""
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from xml.dom import minidom

from test_setup_patch_status import PATCH_STUB, REPO_STUB, SETUP

NAME = "KrzysMak1/android_device_msft_talkman"
KERNEL_NAME = "KrzysMak1/android_kernel_mmo_msm8994"
KERNEL_PATH = "kernel/mmo/msm8994"
BRANCH = "experiment/talkman-24-integration"
BASE_XML = SETUP.with_name("talkman.xml")


class DeviceRefTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.top = self.root / "build with spaces"
        self.manifest = self.top / ".repo/local_manifests/talkman.xml"
        for name, script in (("repo", REPO_STUB), ("patch-stub", PATCH_STUB)):
            f = self.root / name
            f.write_text(script)
            f.chmod(0o755)
        self.env = dict(os.environ, PATH=str(self.root) + os.pathsep + os.environ["PATH"],
                        TALKMAN_TEST_DISPLAY_GIT="", TALKMAN_TEST_DEVICE_GIT="", TALKMAN_TEST_KERNEL_GIT="",
                        TALKMAN_NO_SYNC="1", PATCH_STUB=str(self.root / "patch-stub"),
                        PATCH_OUT="patched-by-offline-stub", PATCH_ERR="", PATCH_RC="73")

    def run_setup(self, *args):
        return subprocess.run([SETUP, self.top, *args], env=self.env, text=True,
                              capture_output=True, timeout=15)

    def test_default_is_byte_identical(self):
        result = self.run_setup()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.manifest.read_bytes(), BASE_XML.read_bytes())

    def test_device_is_only_changed_node(self):
        result = self.run_setup("--latest", "--device-ref", BRANCH)
        self.assertEqual(result.returncode, 0, result.stderr)
        old = minidom.parse(str(BASE_XML))
        new = minidom.parse(str(self.manifest))
        def device(doc):
            return next(p for p in doc.getElementsByTagName("project") if p.getAttribute("name") == NAME)
        self.assertEqual(device(new).getAttribute("revision"), "refs/heads/" + BRANCH)
        device(new).setAttribute("revision", device(old).getAttribute("revision"))
        # Includes the kernel, remote mapping, all other projects and comments.
        self.assertEqual(old.toxml(), new.toxml())
        self.assertNotIn("Verified", result.stdout)

    def test_bad_arguments_are_rejected_before_repo_init(self):
        for args in (["--device-ref"], ["--device-ref", ""], ["--device-ref", "-b"],
                     ["--device-ref", "f00dbab"], ["--device-ref", "HEAD"],
                     ["--device-ref", "refs/tags/test"], ["--device-ref", "feature..old"],
                     ["--device-ref", "feature@{1}"], ["--device-ref", "one;two"],
                     ["--device-ref", "a b"], ["--device-ref", "bad/../path"],
                     ["--device-ref", "ok", "--device-ref", "again"]):
            with self.subTest(args=args):
                self.assertNotEqual(self.run_setup(*args).returncode, 0)
                self.assertFalse(self.top.exists())

    def test_ambiguous_xml_not_rewritten(self):
        tree = minidom.parse(str(BASE_XML))
        entry = next(p for p in tree.getElementsByTagName("project") if p.getAttribute("name") == NAME)
        tree.documentElement.appendChild(entry.cloneNode(True))
        fixture = self.root / "ambiguous.xml"
        data = tree.toxml(encoding="UTF-8")
        fixture.write_bytes(data)
        proc = subprocess.run([sys.executable, SETUP.with_name("device-ref.py"),
                               "write", fixture, BRANCH], capture_output=True)
        self.assertNotEqual(proc.returncode, 0)
        self.assertEqual(fixture.read_bytes(), data)

    def donor(self, kind="device"):
        path = self.root / ("donor-" + kind)
        def git(*args):
            return subprocess.check_output(["git", "-C", str(path), *args], text=True).strip()
        path.mkdir()
        git("init", "-q", "-b", "lineage-24.0")
        git("config", "user.name", "test")
        git("config", "user.email", "test@example.invalid")
        git("-c", "commit.gpgsign=false", "commit", "-qm", kind + " baseline", "--allow-empty")
        base = git("rev-parse", "HEAD")
        git("switch", "-q", "-c", BRANCH)
        git("-c", "commit.gpgsign=false", "commit", "-qm", "integration", "--allow-empty")
        head = git("rev-parse", "HEAD")
        self.env.update({f"TALKMAN_TEST_{kind.upper()}_GIT": str(path), "TALKMAN_NO_SYNC": ""})
        return base, head

    def test_branch_head_verified_before_patcher(self):
        _, head = self.donor()
        self.env["TALKMAN_TEST_DEVICE_AT"] = head
        r = self.run_setup("--device-ref", "refs/heads/" + BRANCH)
        self.assertEqual(r.returncode, 73, r.stderr)  # Deliberate stub exit.
        self.assertIn(f"Verified device/msft/talkman: {head}", r.stdout)
        self.assertIn("patched-by-offline-stub", r.stdout)

    def test_exact_commit_verified_before_patcher(self):
        _, head = self.donor()
        self.env["TALKMAN_TEST_DEVICE_AT"] = head
        r = self.run_setup("--device-ref", head.upper(), "--latest")
        self.assertEqual(r.returncode, 73, r.stderr)
        self.assertIn(f"Verified device/msft/talkman: {head} ({head})", r.stdout)
        doc = minidom.parse(str(self.manifest))
        self.assertEqual([x.getAttribute("revision") for x in doc.getElementsByTagName("project")
                          if x.getAttribute("name") == NAME], [head])

    def test_wrong_device_commit_stops_before_patcher(self):
        base, head = self.donor()
        self.env["TALKMAN_TEST_DEVICE_AT"] = base
        r = self.run_setup("--device-ref", BRANCH)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f"expected {head}", r.stderr)
        self.assertIn(f"checked out {base}", r.stderr)
        self.assertNotIn("patched-by-offline-stub", r.stdout)

    def test_dirty_checkout_is_refused_without_removing_changes(self):
        _, head = self.donor()
        device = self.top / "device/msft/talkman"
        device.parent.mkdir(parents=True)
        subprocess.run(["git", "clone", "-q", "--no-hardlinks", "-o", "gh",
                        self.env["TALKMAN_TEST_DEVICE_GIT"], device], check=True)
        local_file = device / "uncommitted-test-data"
        local_file.write_text("unchanged")
        result = subprocess.run([sys.executable, SETUP.with_name("device-ref.py"), "verify",
                                 self.top, head], capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("dirty", result.stderr)
        self.assertEqual(local_file.read_text(), "unchanged")

    def test_missing_ref_stops_before_patcher(self):
        _, head = self.donor()
        self.env["TALKMAN_TEST_DEVICE_AT"] = head
        r = self.run_setup("--device-ref", "nonexistent/test")
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn("patched-by-offline-stub", r.stdout)


    def test_kernel_only_changes_exact_node_in_no_sync_manifest(self):
        r = self.run_setup("--kernel-ref", "lineage-24.0-experimental")
        self.assertEqual(r.returncode, 0, r.stderr)
        new, old = (minidom.parse(str(p)) for p in (self.manifest, BASE_XML))
        entry = next(p for p in new.getElementsByTagName("project") if p.getAttribute("name") == KERNEL_NAME)
        self.assertEqual(entry.getAttribute("revision"), "refs/heads/lineage-24.0-experimental")
        entry.setAttribute("revision", "lineage-24.0-experimental")
        self.assertEqual(new.toxml(), old.toxml())
        self.assertNotIn("Verified", r.stdout)

    def test_two_independent_checkouts_verified_before_patcher(self):
        _, device = self.donor()
        _, kernel = self.donor("kernel")
        self.env.update(TALKMAN_TEST_DEVICE_AT=device, TALKMAN_TEST_KERNEL_AT=kernel)
        r = self.run_setup("--kernel-ref", kernel.upper(), "--latest", "--device-ref", BRANCH)
        self.assertEqual(r.returncode, 73, r.stderr)
        self.assertIn(f"Verified device/msft/talkman: {device}", r.stdout)
        self.assertIn(f"Verified {KERNEL_PATH}: {kernel} ({kernel})", r.stdout)
        self.assertIn("patched-by-offline-stub", r.stdout)
        doc = minidom.parse(str(self.manifest))
        entries = {p.getAttribute("name"): p.getAttribute("revision") for p in doc.getElementsByTagName("project")}
        self.assertEqual((entries[NAME], entries[KERNEL_NAME]), ("refs/heads/" + BRANCH, kernel))

    def test_explicit_heads_reverified_after_all_local_stages(self):
        _, device = self.donor()
        _, kernel = self.donor("kernel")
        self.env.update(TALKMAN_TEST_DEVICE_AT=device, TALKMAN_TEST_KERNEL_AT=kernel,
                        PATCH_OUT="OK    fixture/0001.patch", PATCH_RC="0")
        bootstrap = self.root / "bootstrap"
        shutil.copytree(SETUP.parent, bootstrap)
        # Keep this fixture offline: only verify the selected revision contract.
        # The local patch stages have their own integration tests.
        for helper in ("apply-vsync-poll.py", "apply-installd-copy-fallback.py",
                       "apply-audio-gain-cal.py", "apply-audio-hwdep-close.py",
                       "apply-audio-optional-hidl.py", "apply-rgb-static-trigger.py"):
            (bootstrap / helper).write_text("print('completed " + helper + "')\n")
        # The exact vendor postimage check has its own fixture, not a local Git donor.
        (bootstrap / "verify-kernel-gcc-restore.sh").write_text(
            '#!/bin/bash\nset -eu\nprintf "%s\\n" "gcc-restore: orchestration stub"\n')
        result = subprocess.run([bootstrap / "setup.sh", self.top,
                                 "--device-ref", BRANCH, "--kernel-ref", kernel],
                                env=self.env, text=True, capture_output=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        last_stage = lines.index("completed apply-rgb-static-trigger.py")
        self.assertLess(lines.index(f"Verified device/msft/talkman: {device} (refs/heads/{BRANCH})"),
                        last_stage)
        self.assertGreater(lines.index(f"Verified device/msft/talkman: {device} ({device})"),
                           last_stage)
        self.assertEqual(lines.count(f"Verified {KERNEL_PATH}: {kernel} ({kernel})"), 2)
        self.assertEqual(lines[-1], f"Verified {KERNEL_PATH}: {kernel} ({kernel})")

    def test_kernel_named_tracking_head_is_verified(self):
        _, head = self.donor("kernel")
        self.env["TALKMAN_TEST_KERNEL_AT"] = head
        r = self.run_setup("--kernel-ref", "refs/heads/" + BRANCH)
        self.assertEqual(r.returncode, 73, r.stderr)
        self.assertIn(f"Verified {KERNEL_PATH}: {head} (refs/heads/{BRANCH})", r.stdout)
        self.assertNotIn("Verified device/", r.stdout)

    def test_wrong_kernel_head_stops_before_patcher(self):
        old, wanted = self.donor("kernel")
        self.env["TALKMAN_TEST_KERNEL_AT"] = old
        r = self.run_setup("--kernel-ref", wanted)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f"expected {wanted}", r.stderr)
        self.assertIn(f"checked out {old}", r.stderr)
        self.assertNotIn("patched-by-offline-stub", r.stdout)

    def test_kernel_dirty_checkout_and_missing_branch_stop_before_patcher(self):
        _, head = self.donor("kernel")
        self.env["TALKMAN_TEST_KERNEL_AT"] = head
        r = self.run_setup("--kernel-ref", "missing/branch")
        self.assertNotEqual(r.returncode, 0)
        self.assertNotIn("patched-by-offline-stub", r.stdout)
        with (self.root / "repo").open("w") as out:
            out.write('#!/bin/sh\nexit 0\n')  # The existing checkout is used as-is.
        self.assertTrue((self.top / KERNEL_PATH / ".git").exists())
        dirty = self.top / KERNEL_PATH / "untracked"
        dirty.write_text("owner change")
        subprocess.run(["git", "-C", self.top / KERNEL_PATH, "config", "status.showUntrackedFiles", "no"], check=True)
        r = self.run_setup("--kernel-ref", head)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("dirty", r.stderr)
        self.assertNotIn("patched-by-offline-stub", r.stdout)
        self.assertEqual(dirty.read_text(), "owner change")

    def test_requested_kernel_checkout_is_required(self):
        self.env["TALKMAN_NO_SYNC"] = ""
        r = self.run_setup("--kernel-ref", "lineage-24.0-experimental")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(f"{KERNEL_PATH}: missing repo checkout", r.stderr)
        self.assertNotIn("patched-by-offline-stub", r.stdout)

    def test_kernel_bad_refs_fail_before_init(self):
        for args in (["--kernel-ref"], ["--kernel-ref", "abcd"], ["--kernel-ref", "refs/tags/foo"],
                     ["--kernel-ref", "bad..ref"], ["--kernel-ref", "main", "--kernel-ref", "main"]):
            with self.subTest(args=args):
                self.assertNotEqual(self.run_setup(*args).returncode, 0)
                self.assertFalse(self.top.exists())

    def test_unexpected_kernel_mapping_leaves_both_revisions_unchanged(self):
        src = self.root / "bootstrap"
        shutil.copytree(SETUP.parent, src)
        for key, value in (("path", "kernel/wrong"), ("name", "other/android_kernel"),
                           ("remote", "other"), ("upstream", "refs/heads/something"),
                           ("duplicate", "")):
            with self.subTest(key=key):
                doc = minidom.parse(str(BASE_XML))
                entry = next(p for p in doc.getElementsByTagName("project") if p.getAttribute("name") == KERNEL_NAME)
                if key == "duplicate":
                    doc.documentElement.appendChild(entry.cloneNode(True))
                else:
                    entry.setAttribute(key, value)
                original = doc.toxml(encoding="UTF-8")
                (src / "talkman.xml").write_bytes(original)
                r = subprocess.run([src / "setup.sh", self.top, "--device-ref", BRANCH,
                                    "--kernel-ref", "test"], env=self.env, capture_output=True, text=True)
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("kernel", r.stderr.lower())
                self.assertTrue(self.manifest.exists())
                self.assertEqual(self.manifest.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
