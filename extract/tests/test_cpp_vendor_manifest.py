"""Verify the public CPP wrapper's actual extraction manifest and installer.

Only source text is read. Execute the real manifest and vendor-tree installer
functions in a temporary directory, with no firmware, generated tables, APKs,
network, or other extraction stages.
"""
import ast
import hashlib
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest

EXTRACT = Path(__file__).resolve().parents[1]
PATH = '@vendor/talkman_cpp_chromatix.c'
SOURCE = EXTRACT / 'vendor-tree/talkman_cpp_chromatix.c'


def api():
    wanted = {'Row', 'load_manifest', 'sha_of', 'status_of', 'Ctx', 'stage_vendor_tree'}
    parsed = ast.parse((EXTRACT / 'extract_all.py').read_text())
    nodes = [node for node in parsed.body if getattr(node, 'name', '') in wanted]
    assert {node.name for node in nodes} == wanted
    namespace = {'os': os, 'hashlib': hashlib, 'HERE': str(EXTRACT),
                 'winfw': SimpleNamespace(sha256_file=lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest())}
    exec(compile(ast.Module(body=nodes, type_ignores=[]), '<public installer functions>', 'exec'), namespace)
    return namespace


class CppVendorManifest(unittest.TestCase):
    def setUp(self):
        self.api = api()
        rows = [r for r in self.api['load_manifest'](EXTRACT / 'sha256-manifest.txt') if r.path == PATH]
        self.assertEqual(len(rows), 1)
        self.row = rows[0]

    def test_exact_public_wrapper_metadata(self):
        data = SOURCE.read_bytes()
        self.assertEqual(self.row.group, 'vendor-tree')
        self.assertEqual(self.row.source, 'vendor-tree/talkman_cpp_chromatix.c')
        self.assertEqual(self.row.size, len(data))
        self.assertEqual(self.row.sha, hashlib.sha256(data).hexdigest())

    def test_fresh_and_stale_wrapper_install(self):
        for existing in (None, b'stale public wrapper fixture'):
            with self.subTest(existing=existing), tempfile.TemporaryDirectory() as d:
                args = SimpleNamespace(out=str(Path(d) / 'proprietary'), allow_mismatch=False)
                ctx = self.api['Ctx'](args, [self.row])
                target = Path(d) / 'talkman_cpp_chromatix.c'
                if existing is not None:
                    target.write_bytes(existing)
                self.assertEqual(ctx.todo('vendor-tree'), [self.row])
                self.api['stage_vendor_tree'](ctx)
                self.assertFalse(ctx.refused)
                self.assertEqual(target.read_bytes(), SOURCE.read_bytes())
                self.assertEqual(ctx.todo('vendor-tree'), [])

    def test_wrong_bytes_refused(self):
        with tempfile.TemporaryDirectory() as d:
            args = SimpleNamespace(out=str(Path(d) / 'proprietary'), allow_mismatch=False)
            ctx = self.api['Ctx'](args, [self.row])
            target = Path(d) / 'talkman_cpp_chromatix.c'
            self.assertFalse(ctx.install(self.row, data=b'not the public source'))
            self.assertIn(PATH, ctx.refused)
            self.assertFalse(target.exists())


if __name__ == '__main__':
    unittest.main()
