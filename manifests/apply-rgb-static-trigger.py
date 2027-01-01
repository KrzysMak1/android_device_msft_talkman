#!/usr/bin/env python3
"""Claim legacy static RGB triggers on an explicit lit framework state."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

BASE = '17defbdde35213d2fe2cb64815b128b0b690b10f'
FILE = 'light/devices/RgbLedDevice.cpp'
BEFORE = '808bf6b6579c29bd619be465474f81dc5a6f940812a9330956ccccecefef3e0e'
AFTER = '98ce5b3885abcebb17db48ecb55e48f4656119b0ee4d54d7668efd0a3a112d8e'
PATCH = Path(__file__).resolve().parent / 'patches/talkman-rgb-static-trigger.patch'
PATCH_HASH = '36fc3e801b9d538a4f1f549094c45c736175c43bc73538808d97e84de50dea67'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def apply(root):
    if root.is_symlink() or not root.is_dir():
        raise ValueError('expected a local hardware/lineage/interfaces project directory')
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
        print('rgb-static-trigger: already applied')
        return
    if contents != BEFORE:
        raise ValueError('unrecognized source; no files changed')
    args = ['--whitespace=error-all', '--include=' + FILE, str(PATCH)]
    git('apply', '--check', *args)
    git('apply', *args)
    if digest(source) != AFTER:
        raise ValueError('unexpected result after patch')
    print('rgb-static-trigger: applied')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('interfaces_tree', type=Path)
    try:
        apply(parser.parse_args().interfaces_tree)
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit('rgb-static-trigger: ' + str(err))
