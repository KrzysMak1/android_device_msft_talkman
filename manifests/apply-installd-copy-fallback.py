#!/usr/bin/env python3
"""Apply the reviewed ENOSYS-only copy fallback to the selected frameworks/native source."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

BASE = '2366c0f273df2d37a667e96c1c267d3459bf4568'
PATCH = Path(__file__).resolve().parent / 'patches/installd-copy-fallback.patch'
PATCH_SHA256 = '086abfa076141e0a572fc8dfa8f119d9a154a242c0fe6ccfa05f970a438d637e'
FILE = 'cmds/installd/utils.cpp'
BEFORE = '5e4028dd92293e0b559b0e6ba5a77aecbf5d26c45520de60022d7db0fe230e56'
AFTER = '3c3919eb0a5f0f225d2f855708deb5a52a56d65cce3d9a6024f254e16a9dd71b'


def apply(root):
    if not root.is_dir() or root.is_symlink():
        raise ValueError('frameworks/native repository directory missing or symlinked')
    root = root.resolve()

    def git(*args):
        return subprocess.check_output(['git', '-C', str(root), *args], text=True).strip()

    def state():
        f = root / FILE
        if f.resolve() != f or not f.is_file():
            raise ValueError('not a regular source file: ' + FILE)
        return hashlib.sha256(f.read_bytes()).hexdigest()

    if Path(git('rev-parse', '--show-toplevel')).resolve() != root:
        raise ValueError('not the frameworks/native project root')
    git('merge-base', '--is-ancestor', BASE, 'HEAD')
    git('diff', '--cached', '--quiet', '--', FILE)
    if hashlib.sha256(PATCH.read_bytes()).hexdigest() != PATCH_SHA256:
        raise ValueError('local patch differs from its reviewed bytes')
    actual = state()
    if actual == AFTER:
        print('installd-copy-fallback: already applied')
        return
    if actual != BEFORE:
        raise ValueError('unrecognized source; no files changed')
    flags = ['--whitespace=error', '--include=' + FILE]
    git('apply', '--check', *flags, str(PATCH))
    git('apply', *flags, str(PATCH))
    if state() != AFTER:
        raise ValueError('unexpected post-apply contents')
    print('installd-copy-fallback: applied')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('native_tree', type=Path)
    try:
        apply(parser.parse_args().native_tree)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit('installd-copy-fallback: ' + str(error))
