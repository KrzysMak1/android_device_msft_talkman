#!/usr/bin/env python3
"""Apply one reviewed local patch to the selected generic audio HAL only."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

BASE = 'e54c7e978741afce8251acfd738696f48b3f9d68'
PATCH = Path(__file__).resolve().parent / 'patches/msm8994-audio-gain-cal-guard.patch'
PATCH_SHA256 = '623320ba88982910fa3c1b6cbfd3929b82176269cb39390336751d64d13bc415'
FILE = 'hal/msm8974/platform.c'
BEFORE = '03f0fa8d0c8f1b0f3e80bcb952062c8b2725931132c2efa5d25bddd7986d9191'
AFTER = 'aec4764b16dffb4ef604fbdcdf18a0319e21f7a2ce677c1da82fe462f571d7e7'


def apply(root):
    if not root.is_dir() or root.is_symlink():
        raise ValueError('audio repository directory missing or symlinked')
    root = root.resolve()

    def git(*args):
        return subprocess.check_output(['git', '-C', str(root), *args], text=True).strip()

    def state():
        f = root / FILE
        if f.is_symlink() or not f.is_file():
            raise ValueError('not a regular source file: ' + FILE)
        return hashlib.sha256(f.read_bytes()).hexdigest()

    if Path(git('rev-parse', '--show-toplevel')).resolve() != root:
        raise ValueError('not the audio project root')
    git('merge-base', '--is-ancestor', BASE, 'HEAD')
    actual = state()
    if actual == AFTER:
        print('audio-gain-cal: already applied')
        return
    if actual != BEFORE:
        raise ValueError('unrecognized source; no files changed')
    if hashlib.sha256(PATCH.read_bytes()).hexdigest() != PATCH_SHA256:
        raise ValueError('local patch differs from its reviewed bytes')
    git('diff', '--cached', '--quiet', '--', FILE)
    flags = ['--whitespace=error', '--include=' + FILE]
    git('apply', '--check', *flags, str(PATCH))
    git('apply', *flags, str(PATCH))
    if state() != AFTER:
        raise ValueError('unexpected post-apply contents')
    print('audio-gain-cal: applied')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('audio_tree', type=Path)
    try:
        apply(parser.parse_args().audio_tree)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit('audio-gain-cal: ' + str(error))
