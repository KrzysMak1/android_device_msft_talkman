"""Offline tests of tools/talkman-vendor-files.py with made-up file contents."""

import contextlib
import importlib.util
import io
from pathlib import Path
import struct
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location(
    'vendor_files', Path(__file__).resolve().parents[1] / 'talkman-vendor-files.py')
vf = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(vf)


class VendorFilesTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.folder = self.root / vf.FIRMWARE
        self.folder.mkdir(parents=True)
        for name in ('LUMIA_FIRMWARE', 'WIFI', 'ATH10K_SHA256', 'PN547_C_SHA256'):
            self.addCleanup(setattr, vf, name, getattr(vf, name))
        vf.LUMIA_FIRMWARE = {'adsp.mdt': vf.digest(b'950')}
        vf.WIFI = {n: (vf.digest(b'lumia ' + n.encode()), vf.digest(b'xl ' + n.encode())) for n in vf.WIFI}

    def run_quiet(self, function, *args):
        with contextlib.redirect_stdout(io.StringIO()):
            return function(*args)

    def test_check_finds_missing_wrong_and_boot_firmware(self):
        self.assertEqual(self.run_quiet(vf.check, self.root), ['missing: adsp.mdt'])
        (self.folder / 'adsp.mdt').write_bytes(b'950 XL')
        (self.folder / 'mba.b00').write_bytes(b'x')
        found = self.run_quiet(vf.check, self.root)
        self.assertEqual(len(found), 2, found)
        (self.folder / 'adsp.mdt').write_bytes(b'950')
        (self.folder / 'mba.b00').unlink()
        self.assertEqual(self.run_quiet(vf.check, self.root), [])

    def test_wifi_replaces_only_known_files_and_only_with_verified_ones(self):
        name = 'bdwlan30.bin'
        target = self.folder / name
        target.write_bytes(b'xl ' + name.encode())
        with self.assertRaises(ValueError):
            vf.install_wifi(self.root, {name: b'something else'})
        self.assertEqual(target.read_bytes(), b'xl ' + name.encode())
        self.run_quiet(vf.install_wifi, self.root, {name: b'lumia ' + name.encode()})
        self.assertEqual(target.read_bytes(), b'lumia ' + name.encode())
        target.write_bytes(b'local file')
        with self.assertRaises(ValueError):
            vf.install_wifi(self.root, {name: b'lumia ' + name.encode()})
        self.assertEqual(target.read_bytes(), b'local file')

    def test_ath10k_split(self):
        package = b'QCA-ATH10K\0\0'
        for key, data in ((3, b'firmware!'), (4, b'otp')):
            package += struct.pack('<II', key, len(data)) + data + b'\0' * (-len(data) % 4)
        with self.assertRaises(ValueError):
            vf.ath10k_split(package)
        vf.ATH10K_SHA256 = vf.digest(package)
        self.assertEqual(vf.ath10k_split(package), {'qwlan30.bin': b'firmware!', 'otp30.bin': b'otp'})

    def test_nfc_writes_only_the_expected_image_and_only_owner_local(self):
        (self.root / 'nfc/src').mkdir(parents=True)
        with self.assertRaises(ValueError):
            vf.install_nfc(self.root, b'\x00\x01')
        self.assertFalse((self.root / 'nfc/src/owner-local').exists())
        vf.PN547_C_SHA256 = vf.digest(vf.pn547_c_array(b'\x00\x01'))
        self.run_quiet(vf.install_nfc, self.root, b'\x00\x01')
        self.run_quiet(vf.install_nfc, self.root, b'\x00\x01')
        text = (self.root / 'nfc/src/owner-local/libpn547_fw.c').read_text()
        self.assertIn('0x00, 0x01', text)
        self.assertFalse((self.root / 'nfc/src/owner-local/enable-32').exists())


if __name__ == '__main__':
    unittest.main()
