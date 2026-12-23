#!/usr/bin/env python3
"""Apply the independent, one-line HWDEP descriptor cleanup to pinned generic audio."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

BASE = 'e54c7e978741afce8251acfd738696f48b3f9d68'
FILE = 'hal/audio_extn/hwdep_cal.c'
BEFORE = 'ada4a58a9754fd099e8acf44e8e06479cdf276acaa1b70571bc713a1f28a0d24'
AFTER = '7f1c65f58dbe86783a450c7bb13f6169d4e63d6c044814593a7f578a58de30bf'
PATCH = Path(__file__).resolve().parent / 'patches/msm8994-audio-hwdep-close.patch'
PATCH_HASH = '836fd5f64b95292e2fde96187b3630b1c9ab8e186bab32b1a958ca1b3457e28a'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def apply(root):
    if root.is_symlink() or not root.is_dir():
        raise ValueError('expected a local audio project directory')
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
        print('audio-hwdep-close: already applied')
        return
    if contents != BEFORE:
        raise ValueError('unrecognized source; no files changed')
    args = ['--whitespace=error-all', '--include=' + FILE, str(PATCH)]
    git('apply', '--check', *args)
    git('apply', *args)
    if digest(source) != AFTER:
        raise ValueError('unexpected result after patch')
    print('audio-hwdep-close: applied')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('audio_tree', type=Path)
    try:
        apply(parser.parse_args().audio_tree)
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit('audio-hwdep-close: ' + str(err))
