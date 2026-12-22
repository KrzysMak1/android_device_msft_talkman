"""Device selection contract in setup.sh, using an offline Git donor and stub repo."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from xml.dom import minidom

from test_setup_patch_status import PATCH_STUB, REPO_STUB, SETUP

NAME = "KrzysMak1/android_device_msft_talkman"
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
                        TALKMAN_TEST_DISPLAY_GIT="", TALKMAN_TEST_DEVICE_GIT="",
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

    def donor(self):
        path = self.root / "donor"
        def git(*args):
            return subprocess.check_output(["git", "-C", str(path), *args], text=True).strip()
        path.mkdir()
        git("init", "-q", "-b", "lineage-24.0")
        git("config", "user.name", "test")
        git("config", "user.email", "test@example.invalid")
        git("-c", "commit.gpgsign=false", "commit", "-qm", "baseline", "--allow-empty")
        base = git("rev-parse", "HEAD")
        git("switch", "-q", "-c", BRANCH)
        git("-c", "commit.gpgsign=false", "commit", "-qm", "integration", "--allow-empty")
        head = git("rev-parse", "HEAD")
        self.env.update(TALKMAN_TEST_DEVICE_GIT=str(path), TALKMAN_NO_SYNC="")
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


if __name__ == "__main__":
    unittest.main()
