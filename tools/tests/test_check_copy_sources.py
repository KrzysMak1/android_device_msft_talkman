"""Offline tests of tools/check-copy-sources.py."""

import importlib.util
from pathlib import Path
import tempfile
import unittest

TOOLS = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('copy_sources', TOOLS / 'check-copy-sources.py')
cs = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cs)


class CopySourcesTest(unittest.TestCase):
    def test_this_tree(self):
        self.assertEqual(cs.missing(TOOLS.parent), [])

    def test_missing_source_and_first_rule_wins(self):
        with tempfile.TemporaryDirectory() as d:
            device, vendor = Path(d) / 'device', Path(d) / 'vendor'
            device.mkdir()
            vendor.mkdir()
            (device / 'here').write_text('')
            (device / 'device.mk').write_text(
                'PRODUCT_COPY_FILES += \\\n    $(LOCAL_PATH)/here:vendor/etc/a \\\n'
                '    $(LOCAL_PATH)/gone:vendor/etc/b\n'
                'ifeq (1,1)\nPRODUCT_COPY_FILES += $(LOCAL_PATH)/other:vendor/etc/a\nendif\n')
            (vendor / 'talkman-vendor.mk').write_text(
                'PRODUCT_COPY_FILES += \\\n    vendor/msft/talkman/gone:vendor/etc/a \\\n'
                '    vendor/msft/talkman/blob:vendor/lib/c\n')
            self.assertEqual(cs.missing(device, vendor), [
                'device.mk: $(LOCAL_PATH)/gone', 'device.mk: $(LOCAL_PATH)/other',
                'talkman-vendor.mk: vendor/msft/talkman/blob'])


if __name__ == '__main__':
    unittest.main()
