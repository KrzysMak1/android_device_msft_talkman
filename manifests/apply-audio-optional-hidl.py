#!/usr/bin/env python3
"""Guard optional undeclared HIDL audio registration in pinned Android R1 interfaces."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

BASE = 'a0221f11248a924532444fc7de85d41998b9fe1e'
FILE = 'audio/common/all-versions/default/service/service.cpp'
BEFORE = 'c7f4b76ba6f3f15b671587f58021f64479a3db59514c6b8fbde25efae850a3c8'
AFTER = 'd1d1d60dd45525edf723be1971cbcbf8100a06773e3bdc24b63b03d3c543a3df'
PATCH = Path(__file__).resolve().parent / 'patches/android-r1-audio-optional-hidl.patch'
PATCH_HASH = '885822e1420f5a23ca1ac09bc721e8283cc9b40794a9dcc7dc18278367ab2935'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def apply(root):
    if root.is_symlink() or not root.is_dir():
        raise ValueError('expected a local hardware/interfaces project directory')
    root = root.resolve()
    source = root / FILE
    if source.resolve() != source or not source.is_file():
        raise ValueError('expected regular, non-symlinked source: ' + FILE)

    def git(*args):
        return subprocess.check_output(['git', '-C', str(root), *args], text=True).strip()

    if Path(git('rev-parse', '--show-toplevel')).resolve() != root:
        raise ValueError('not the selected project root')
    git('merge-base', '--is-ancestor', BASE, 'HEAD')
    if digest(PATCH) != PATCH_HASH:
        raise ValueError('unrecognized patch; no files changed')
    git('diff', '--cached', '--quiet', '--', FILE)
    contents = digest(source)
    if contents == AFTER:
        print('audio-optional-hidl: already applied')
        return
    if contents != BEFORE:
        raise ValueError('unrecognized source; no files changed')
    args = ['--whitespace=error-all', '--include=' + FILE, str(PATCH)]
    git('apply', '--check', *args)
    git('apply', *args)
    if digest(source) != AFTER:
        raise ValueError('unexpected result after patch')
    print('audio-optional-hidl: applied')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('interfaces_tree', type=Path)
    try:
        apply(parser.parse_args().interfaces_tree)
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit('audio-optional-hidl: ' + str(err))
