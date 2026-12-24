import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import platform_checkout as p

class MetadataCheck(unittest.TestCase):
    def manifest(self, fetch='https://github.com/', name='LineageOS/android_build', rev=None, extra=''):
        rev = p.SNAPSHOT['build/make'][1] if rev is None else rev
        return f'<manifest><remote name="github" fetch="{fetch}"/><default remote="github" revision="lineage-19.1"/><project path="build/make" name="{name}" revision="{rev}"/>{extra}</manifest>'

    def test_exact_and_missing(self):
        rows = p.compare_manifest(self.manifest())
        self.assertEqual(rows['build/make'], 'EXACT')
        self.assertEqual(rows['frameworks/base'], 'UNKNOWN')

    def test_different_not_ordered(self):
        self.assertEqual(p.compare_manifest(self.manifest(rev='1'*40))['build/make'], 'DIFFERENT')
        self.assertEqual(p.compare_manifest(self.manifest(name='Other/android_build'))['build/make'], 'DIFFERENT')
        self.assertEqual(p.compare_manifest(self.manifest(fetch='https://example.com/'))['build/make'], 'DIFFERENT')
        self.assertEqual(p.compare_manifest(self.manifest(rev='lineage-19.1'))['build/make'], 'UNKNOWN')

    def test_relative_fetch_requires_owner_confirmation(self):
        xml = self.manifest(fetch='..')
        self.assertEqual(p.compare_manifest(xml)['build/make'], 'UNKNOWN')
        self.assertEqual(p.compare_manifest(xml, official_origin=True)['build/make'], 'EXACT')

    def test_ambiguous_credentials_and_duplicates(self):
        self.assertEqual(p.compare_manifest(self.manifest(fetch='https://token@github.com/'))['build/make'], 'UNKNOWN')
        extra='<project name="LineageOS/android_build" path="build/make" revision="' + '1'*40 + '"/>'
        self.assertEqual(p.compare_manifest(self.manifest(extra=extra))['build/make'], 'UNKNOWN')
        self.assertEqual(p.compare_manifest(self.manifest(extra='<remote name="github" fetch="https://github.com/"/>'))['build/make'], 'UNKNOWN')

    def test_reject_unflattened_and_nonliteral_spl(self):
        with self.assertRaises(ValueError):
            p.compare_manifest('<manifest><include name="other.xml"/></manifest>')
        with self.assertRaises(ValueError):
            p.compare_manifest('<!DOCTYPE manifest><manifest/>')
        self.assertEqual(p.read_declared_spl('PLATFORM_SECURITY_PATCH := 2025-03-05\n'), '2025-03-05')
        self.assertIsNone(p.read_declared_spl('PLATFORM_SECURITY_PATCH := $(DATE)\n'))
        self.assertIsNone(p.read_declared_spl('PLATFORM_SECURITY_PATCH := 2025-03-05\nPLATFORM_SECURITY_PATCH := 2025-04-05'))

    def test_cli_no_raw_remote_or_credentials(self):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work)/'manifest.xml'
            path.write_text(self.manifest(fetch='https://secret-token@github.com/'))
            result = subprocess.run([sys.executable, str(Path(p.__file__)), str(path)], text=True, capture_output=True, check=True)
            self.assertNotIn('secret-token', result.stdout+result.stderr)
            data = json.loads(result.stdout)
            self.assertEqual(data['security_coverage'], 'NOT_ASSESSED')
            self.assertEqual(data['representative_projects']['build/make'], 'UNKNOWN')
if __name__ == '__main__': unittest.main()
