#!/usr/bin/env python3
"""Exercise the actual product-copy and prebuilt fstab selectors using GNU make.

No Android tree, device, swap operation or filesystem mounting is needed.
"""
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def selections(variant, size):
    device = (ROOT / "device.mk").read_text()
    product = device[device.index("# init\n"):device.index("# m39: first-stage")]
    with tempfile.TemporaryDirectory() as work:
        work = pathlib.Path(work)
        (work / "clear.mk").write_text("LOCAL_MODULE :=\nLOCAL_SRC_FILES :=\nLOCAL_MODULE_PATH :=\n")
        (work / "prebuilt.mk").write_text(
            "ifeq ($(LOCAL_MODULE),fstab.talkman)\n"
            "fstab_modules := $(fstab_modules) $(LOCAL_MODULE)\n"
            "fstab_source := $(LOCAL_PATH)/$(LOCAL_SRC_FILES)\n"
            "fstab_dest := $(LOCAL_MODULE_PATH)/$(LOCAL_MODULE)\n"
            "endif\n")
        makefile = work / "test.mk"
        makefile.write_text(
            f"LOCAL_PATH := {ROOT}\n"
            "TARGET_COPY_OUT_ROOT := root\nTARGET_COPY_OUT_RAMDISK := ramdisk\n"
            "TARGET_COPY_OUT_VENDOR := vendor\nTARGET_OUT_VENDOR_ETC := vendor/etc\n"
            + product +
            "product_copies := $(filter %:root/fstab.talkman %:ramdisk/fstab.talkman,$(PRODUCT_COPY_FILES))\n"
            "product_modules := $(filter fstab.talkman,$(PRODUCT_PACKAGES))\n"
            f"my-dir = {ROOT}/rootdir\n"
            f"CLEAR_VARS := {work}/clear.mk\nBUILD_PREBUILT := {work}/prebuilt.mk\n"
            f"include {ROOT}/rootdir/Android.mk\n"
            "all:\n"
            "\t@printf 'copies=%s\\npackages=%s\\nmodules=%s\\nsource=%s\\ndest=%s\\n' "
            "'$(product_copies)' '$(product_modules)' '$(fstab_modules)' '$(fstab_source)' '$(fstab_dest)'\n")
        return subprocess.run(
            ["make", "--no-print-directory", "-f", str(makefile), "all",
             f"TARGET_BUILD_VARIANT={variant}", f"TALKMAN_ZRAM_SIZE_MIB={size}"],
            text=True, capture_output=True)


class FstabSelectionTest(unittest.TestCase):
    def assert_selection(self, variant, size, filename, bytes_):
        result = selections(variant, size)
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = dict(line.split("=", 1) for line in result.stdout.splitlines())
        source = ROOT / "rootdir" / "etc" / filename
        self.assertEqual(rows["source"], str(source))
        self.assertEqual(rows["packages"].split(), ["fstab.talkman"])
        self.assertEqual(rows["modules"].split(), ["fstab.talkman"])
        self.assertEqual(rows["dest"], "vendor/etc/fstab.talkman")
        self.assertEqual(rows["copies"].split(), [
            f"{source}:root/fstab.talkman", f"{source}:ramdisk/fstab.talkman"])
        data = source.read_bytes()
        zram_lines = [l for l in data.splitlines() if l.startswith(b"/dev/block/zram0")]
        self.assertEqual(len(zram_lines), 1)
        self.assertIn(f"zramsize={bytes_},notrim".encode(), zram_lines[0])
        if size in ("896", "1536"):
            base = (ROOT / "rootdir/etc/fstab.talkman").read_bytes()
            self.assertEqual(data.replace(f"zramsize={bytes_}".encode(),
                                          b"zramsize=1207959552"), base)

    def test_no_other_fstab_producer_in_selected_makefiles(self):
        product = (ROOT / "device.mk").read_text()
        prebuilt = (ROOT / "rootdir/Android.mk").read_text()
        for destination in ("$(TARGET_COPY_OUT_ROOT)/fstab.talkman",
                            "$(TARGET_COPY_OUT_RAMDISK)/fstab.talkman"):
            self.assertEqual(product.count(destination), 1)
        self.assertNotIn("$(TARGET_COPY_OUT_VENDOR)/etc/fstab.talkman", product)
        self.assertEqual(prebuilt.count("LOCAL_MODULE := fstab.talkman"), 1)

    def test_default_paths_and_bytes(self):
        for variant in ("eng", "userdebug"):
            self.assert_selection(variant, "", "fstab.talkman", 1207959552)
        self.assert_selection("user", "", "fstab-verity.talkman", 533413200)

    def test_debug_experiments(self):
        for variant in ("eng", "userdebug"):
            for size, name, bytes_ in (
                ("896", "fstab-zram896.talkman", 939524096),
                ("1152", "fstab.talkman", 1207959552),
                ("1536", "fstab-zram1536.talkman", 1610612736)):
                with self.subTest(variant=variant, size=size):
                    self.assert_selection(variant, size, name, bytes_)

    def test_invalid_or_duplicate_experiments(self):
        for size in ("0", "896 1536", "896 896", "1536M", "-896", "2048"):
            with self.subTest(size=size):
                result = selections("userdebug", size)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("TALKMAN_ZRAM_SIZE_MIB", result.stderr)
        for size in ("896", "1152", "1536"):
            result = selections("user", size)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("TALKMAN_ZRAM_SIZE_MIB", result.stderr)


if __name__ == "__main__":
    unittest.main()
