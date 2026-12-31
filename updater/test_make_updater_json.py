#!/usr/bin/env python3
"""python3 test_make_updater_json.py"""
import base64
import os
import tempfile
import unittest
import zipfile

import make_updater_json as m


def pack(d, name, variant='ext4-microg', t=100, device='talkman', cert=b'k1', comment=b'signed by SignApk', extra=''):
    path = os.path.join(d, name)
    with zipfile.ZipFile(path, 'w') as z:
        z.writestr('META-INF/com/android/metadata',
                   'ota-type=BLOCK\npost-timestamp=%d\npre-device=%s\n%s' % (t, device, extra))
        z.writestr('META-INF/com/google/android/updater-script', 'ui_print("Variant: %s");\n' % variant)
        z.writestr('META-INF/com/android/otacert', b'-----BEGIN CERTIFICATE-----\n' + base64.b64encode(cert)
                   + b'\n-----END CERTIFICATE-----\n')
        z.comment = comment
    return path


class T(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        self.d = self.t.name

    def tearDown(self):
        self.t.cleanup()

    def p(self, *a, **k):
        return m.read_package(pack(self.d, *a, **k))

    def test_each_variant_gets_its_own_file(self):
        a, b = self.p('a.zip'), self.p('b.zip', 'erofs-f2fs-microg')
        m.check_set([a, b], {})
        self.assertTrue(m.entry(b, m.REPO, 'x')['url'].endswith('/download/x/b.zip'))
        self.assertEqual((a['variant'], b['variant']), ('ext4-microg', 'erofs-f2fs-microg'))

    def test_bad_packages(self):
        for k in (dict(variant='nic'), dict(device='bullhead'), dict(comment=b''), dict(extra='pre-build=x\n')):
            with self.assertRaises(m.Refused):
                self.p('z.zip', **k)

    def test_bad_sets(self):
        a = self.p('a.zip', t=100)
        old = m.entry(a, m.REPO, 'x')
        new = self.p('n.zip', t=101)
        m.check_set([new], {'ext4-microg': [old]})
        for packs, before in (([a], {'ext4-microg': [old]}),                       # same date
                              ([self.p('k.zip', t=101, cert=b'k2')], {'ext4-microg': [old]}),   # key changed
                              ([new, self.p('d.zip')], {}),                        # variant twice
                              ([new, self.p('e.zip', 'ext4-gms', cert=b'k2')], {}),  # two keys
                              ([new], {'erofs-f2fs-microg': [old]})):              # variant forgotten
            with self.assertRaises(m.Refused):
                m.check_set(packs, before)

    def test_other_release_is_latest(self):
        m.check_latest(None, {})
        m.check_latest('a', {'ext4-microg': [1]})
        m.check_latest('a', {}, no_lists_yet=True)
        with self.assertRaises(m.Refused):
            m.check_latest('24.0-x', {'ext4-microg': None})

    def test_testkey(self):
        a = dict(self.p('a.zip'), cert=m.TESTKEY)
        with self.assertRaises(m.Refused):
            m.check_set([a], {})
        m.check_set([a], {}, allow_testkey=True)


if __name__ == '__main__':
    unittest.main()
