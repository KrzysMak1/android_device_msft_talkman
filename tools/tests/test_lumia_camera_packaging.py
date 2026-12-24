#!/usr/bin/env python3
"""Neutral text/JSON/ZIP fixtures; never a signed APK or actual ROM."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import warnings
import zipfile

SCRIPT = Path(__file__).resolve().parents[1] / 'check-lumia-camera-packaging.py'
SOURCE = 'device/msft/talkman/apps/lumiacamera/AparatLumia.apk'
STAGED = 'system/app/AparatLumia/AparatLumia.apk'
ARCHIVE = 'obj/PACKAGING/target_files_intermediates/lineage_talkman-target_files.zip'
MEMBER = 'SYSTEM/app/AparatLumia/AparatLumia.apk'
CERTS = 'META/apkcerts.txt'
NAME = 'AparatLumia'
CERT = 'name="AparatLumia.apk" certificate="PRESIGNED" private_key="" partition="system"'
NEUTRAL = b'NEUTRAL TEST ONLY, not an APK or ROM, 9670 sentinel\n'
DIGEST = hashlib.sha256(NEUTRAL).hexdigest()


class Packaging(unittest.TestCase):
    def setUp(self):
        self.assertTrue(SCRIPT.is_file(), 'The postbuild verification tool is missing.')
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name).resolve() / 'android'
        self.product = self.root / 'out-review' / 'target/product/talkman'
        self.source = self.root / SOURCE
        self.staged = self.product / STAGED
        self.archive = self.product / ARCHIVE
        self.info = self.product / 'module-info.json'
        for path in (self.source, self.staged, self.archive):
            path.parent.mkdir(parents=True, exist_ok=True)
        self.source.write_bytes(NEUTRAL)
        self.staged.write_bytes(NEUTRAL)
        self.modules = {NAME: {'module_name': NAME, 'class': ['APPS'],
                               'path': ['device/msft/talkman/apps/lumiacamera'],
                               'installed': [str(self.staged)]},
                        'unrelated': {'module_name': 'unrelated', 'class': ['ETC'],
                                      'installed': ['out-review/other.txt']}}
        self.write_info()
        self.write_zip()

    def write_info(self):
        self.info.write_text(json.dumps(self.modules), encoding='utf-8')

    def write_zip(self, apk=NEUTRAL, cert=CERT+'\n', extra=(), member=MEMBER):
        with warnings.catch_warnings():
            warnings.simplefilter('ignore', UserWarning)  # intentional duplicate fixture
            with zipfile.ZipFile(self.archive, 'w', compression=zipfile.ZIP_STORED) as out:
                if member is not None:
                    out.writestr(member, apk)
                if cert is not None:
                    out.writestr(CERTS, cert)
                for name, value in extra:
                    out.writestr(name, value)

    def check_cli(self, digest=DIGEST, root=None, product=None):
        return subprocess.run([sys.executable, '-B', str(SCRIPT),
                               '--android-root', str(self.root if root is None else root),
                               '--product-out', str(self.product if product is None else product),
                               '--verified-sha256', digest], text=True, capture_output=True)

    def good(self, **args):
        result = self.check_cli(**args)
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertIn('Packaging byte checks PASS', result.stdout)
        self.assertIn(DIGEST, result.stdout)
        self.assertIn('not signature verification', result.stdout)
        self.assertEqual(result.stderr, '')

    def bad(self, **args):
        result = self.check_cli(**args)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('NOT VERIFIED:', result.stderr)
        self.assertNotIn('PASS', result.stdout)
        return result

    def test_exact_absolute_metadata_and_read_only(self):
        def snapshot():
            return {str(p.relative_to(self.root)): (p.read_bytes(), p.stat().st_mode,
                    p.stat().st_mtime_ns, p.stat().st_ctime_ns)
                    for p in self.root.rglob('*') if p.is_file()}
        before = snapshot()
        self.good()
        self.assertEqual(snapshot(), before)

    def test_exact_root_relative_metadata(self):
        self.modules[NAME]['installed'] = [str(self.staged.relative_to(self.root))]
        self.write_info()
        self.good()

    def test_exact_absolute_source_module_path(self):
        self.modules[NAME]['path'] = [str(self.source.parent)]
        self.write_info()
        self.good()

    def test_wrong_expected_sha(self):
        self.bad(digest='0' * 64)
        for value in ('abc', 'a' * 63, 'g' * 64, DIGEST+'\n'):
            with self.subTest(value=value):
                self.bad(digest=value)

    def test_source_staging_and_archive_must_match(self):
        self.source.write_bytes(b'changed source')
        self.bad()
        self.source.write_bytes(NEUTRAL)
        self.staged.write_bytes(b'changed staging')
        self.bad()
        self.staged.write_bytes(NEUTRAL)
        self.write_zip(apk=b'changed archive')
        self.bad()

    def test_missing_or_empty_fixed_files(self):
        for path in (self.source, self.staged, self.info, self.archive):
            with self.subTest(path=path.name):
                old = path.read_bytes()
                path.unlink()
                self.bad()
                path.write_bytes(b'')
                self.bad()
                path.write_bytes(old)
        self.good()

    def test_wrong_or_noncanonical_roots(self):
        self.bad(root='android')
        self.bad(root=str(self.root)+'/../android')
        self.bad(product=str(self.product)+'/../talkman')
        self.bad(product=self.root)
        alias = self.root.parent / 'alias'
        alias.symlink_to(self.root, target_is_directory=True)
        self.bad(root=alias, product=alias / self.product.relative_to(self.root))
        other = self.root.parent / 'other/target/product/talkman'
        other.mkdir(parents=True)
        self.bad(product=other)

    def test_symlink_input_or_parent(self):
        other = self.root.parent / 'outside'
        other.write_bytes(NEUTRAL)
        self.source.unlink()
        self.source.symlink_to(other)
        self.bad()
        self.source.unlink()
        self.source.write_bytes(NEUTRAL)
        folder = self.staged.parent
        moved = folder.with_name('actual-copy')
        folder.rename(moved)
        folder.symlink_to(moved, target_is_directory=True)
        self.bad()

    def test_hardlinked_source_staging_refused(self):
        self.staged.unlink()
        os.link(self.source, self.staged)
        self.bad()

    def test_duplicate_json_key_at_top_or_nested(self):
        record = json.dumps(self.modules[NAME])
        self.info.write_text('{"AparatLumia":'+record+',"AparatLumia":'+record+'}')
        self.bad()
        self.info.write_text('{"AparatLumia":{"module_name":"bad",'+record[1:]+'}')
        self.bad()

    def test_missing_module_or_incorrect_identity(self):
        record = self.modules.pop(NAME)
        self.write_info()
        self.bad()
        self.modules[NAME] = record
        for key, wrong in [('module_name','different'), ('class',['ETC']),
                           ('path',['some/other/module']), ('installed',[]),
                           ('installed',[str(self.staged), str(self.staged)])]:
            with self.subTest(key=key, wrong=wrong):
                old = record[key]
                record[key] = wrong
                self.write_info()
                self.bad()
                record[key] = old

    def test_incorrect_or_ambiguous_installed_path(self):
        for wrong in ('system/app/AparatLumia/AparatLumia.apk',
                      str(self.staged).replace('/app/', '/priv-app/'),
                      str(self.staged.parent)+'/../AparatLumia/AparatLumia.apk',
                      str(self.staged).replace('/app/', '//app/')):
            with self.subTest(wrong=wrong):
                self.modules[NAME]['installed'] = [wrong]
                self.write_info()
                self.bad()

    def test_competing_module_or_path(self):
        other = self.modules['unrelated']
        other['installed'] = [str(self.staged)]
        self.write_info()
        self.bad()
        other['installed'] = ['out-review/target/product/talkman/vendor/app/other/AparatLumia.apk']
        self.write_info()
        self.bad()
        other.pop('installed')
        other['module_name'] = NAME
        self.write_info()
        self.bad()

    def test_missing_or_wrong_archive_member(self):
        self.write_zip(member=None)
        self.bad()
        self.write_zip(member='VENDOR/app/AparatLumia/AparatLumia.apk')
        self.bad()

    def test_duplicate_or_alias_archive_names(self):
        for extra in ((MEMBER,NEUTRAL), (CERTS,CERT+'\n'),
                      ('SYSTEM/app/other/AparatLumia.apk', NEUTRAL),
                      ('SYSTEM/app/other/aparatlumia.apk', NEUTRAL),
                      ('SYSTEM/app/AparatLumia/../AparatLumia/AparatLumia.apk',NEUTRAL),
                      ('SYSTEM/app//AparatLumia/AparatLumia.apk',NEUTRAL),
                      ('SYSTEM\\app\\AparatLumia\\AparatLumia.apk', NEUTRAL),
                      ('/SYSTEM/app/AparatLumia/AparatLumia.apk', NEUTRAL),
                      ('unrelated/../ambiguous.txt', b'neutral')):
            with self.subTest(extra=extra[0]):
                self.write_zip(extra=(extra,))
                self.bad()

    def test_target_zip_entry_must_be_regular(self):
        for mode in (stat.S_IFLNK, stat.S_IFDIR, stat.S_IFIFO):
            with self.subTest(mode=mode):
                entry = zipfile.ZipInfo(MEMBER)
                entry.create_system = 3
                entry.external_attr = (mode | 0o644) << 16
                self.write_zip(member=entry)
                self.bad()

    def test_target_zip_ancestor_must_be_directory(self):
        for name in ('SYSTEM/app/AparatLumia', 'META'):
            with self.subTest(name=name):
                entry = zipfile.ZipInfo(name)
                entry.create_system = 3
                entry.external_attr = (stat.S_IFLNK | 0o777) << 16
                self.write_zip(extra=((entry,b'elsewhere'),))
                self.bad()
        self.write_zip(extra=(('SYSTEM/app/AparatLumia', b'not a directory'),))
        self.bad()

    def test_malformed_deflate_returns_controlled_error(self):
        with zipfile.ZipFile(self.archive, 'w', compression=zipfile.ZIP_DEFLATED) as out:
            out.writestr(MEMBER, NEUTRAL)
            out.writestr(CERTS, CERT+'\n')
        with zipfile.ZipFile(self.archive, 'r') as out:
            offset = out.getinfo(MEMBER).header_offset
        data = bytearray(self.archive.read_bytes())
        name_len, extra_len = struct.unpack_from('<HH', data, offset+26)
        # Invalid DEFLATE block type 3, independent of actual production data.
        data[offset+30+name_len+extra_len] = 0x07
        self.archive.write_bytes(data)
        self.bad()

    def test_target_zip_crc_failure(self):
        data = self.archive.read_bytes()
        self.assertEqual(data.count(NEUTRAL), 1)
        self.archive.write_bytes(data.replace(NEUTRAL, bytes([NEUTRAL[0]^1])+NEUTRAL[1:]))
        self.bad()

    def test_presigned_record_exact_single_row(self):
        for cert in (None, '', CERT, CERT+'\r\n', CERT+'\x85\n',
                     CERT+'\n'+CERT+'\n', CERT.replace('PRESIGNED','platform'),
                     CERT.replace('private_key=""', 'private_key="key.pk8"'),
                     CERT.replace('partition="system"','partition="vendor"'),
                     CERT.replace(' partition=', ' compressed="gz" partition='),
                     CERT.replace('name=', 'name = '), CERT+' unexpected="x"',
                     'name="unrelated.apk" certificate="PRESIGNED" private_key="" partition="system"\n'):
            with self.subTest(cert=cert):
                self.write_zip(cert=cert)
                self.bad()
        self.write_zip(cert='name="unrelated.apk" certificate="a" private_key="b" partition="system"\n'+CERT+'\n')
        self.good()

    def test_unrelated_archive_entries_and_directories_are_allowed(self):
        self.write_zip(extra=(('SYSTEM/',b''),('SYSTEM/app/',b''),('SYSTEM/app/Other.apk',b'neutral unrelated')))
        self.good()

    def test_malformed_archive_or_json(self):
        data = self.archive.read_bytes()
        self.archive.write_bytes(b'not a ZIP')
        self.bad()
        self.archive.write_bytes(data)
        self.info.write_text('[]')
        self.bad()
        self.info.write_text('{broken JSON')
        self.bad()

    def test_mutation_after_read_is_not_reported_success(self):
        spec = importlib.util.spec_from_file_location('neutral_packaging', SCRIPT)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        original = module.digest_stream
        calls = 0

        def mutate_after_first_hash(*args, **kwargs):
            nonlocal calls
            result = original(*args, **kwargs)
            calls += 1
            if calls == 1:
                old = self.source.stat()
                os.utime(self.source, ns=(old.st_atime_ns, old.st_mtime_ns+1000000))
            return result

        with mock.patch.object(module,'digest_stream',side_effect=mutate_after_first_hash):
            with self.assertRaises(module.VerificationError):
                module.verify_packaging(str(self.root),str(self.product),DIGEST)
        self.assertGreater(calls,0)


if __name__ == '__main__':
    unittest.main(verbosity=2)
