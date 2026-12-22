#!/usr/bin/env python3
"""Apply one reviewed local patch to the selected msm8994 display HAL only."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

BASE = '547dcd0bbe974a3f7540f134de592e6687674bec'
PATCH = Path(__file__).resolve().parent / 'patches/msm8994-display-vsync-poll.patch'
PATCH_SHA256 = 'bbd9bdb9fd25e3301debfa1c9bfe9c0df6a670e76fbf787039218acffe202d5c'
FILES = ('libhwcomposer/hwc_vsync.cpp', 'libhwcomposer/vsync_poll_fds.h')
BEFORE = ('633de394bce52a3283d9e5823283247fd40785b23055409f802dc4cc612e1e4a', None)
AFTER = ('3a15a1ba346ec579ab9798b249e5ac2bf41e4475a2a51791a2653ff1daddd4cf',
         'c9961b8c23bfefd78ce4e02f15148dc169ba921aaead507a9b15f3d449a84582')


def state(root):
    hashes = []
    if (root / 'libhwcomposer').is_symlink():
        raise ValueError('refusing symlinked libhwcomposer directory')
    for name in FILES:
        f = root / name
        if f.is_symlink() or (f.exists() and not f.is_file()):
            raise ValueError('not a regular source file: ' + name)
        hashes.append(hashlib.sha256(f.read_bytes()).hexdigest() if f.exists() else None)
    return tuple(hashes)


def apply(root):
    # Reject a nested directory of an unrelated project. Repo worktrees are supported.
    if not root.is_dir() or root.is_symlink():
        raise ValueError('display repository directory missing or symlinked')
    root = root.resolve()

    def git(*args):
        return subprocess.check_output(['git', '-C', str(root), *args], text=True).strip()

    if Path(git('rev-parse', '--show-toplevel')).resolve() != root:
        raise ValueError('not the display project root')
    git('merge-base', '--is-ancestor', BASE, 'HEAD')
    actual = state(root)
    if actual == AFTER:
        print('vsync-poll: already applied')
        return
    if actual != BEFORE:
        raise ValueError('unrecognized source or existing header; no files changed')
    if hashlib.sha256(PATCH.read_bytes()).hexdigest() != PATCH_SHA256:
        raise ValueError('local patch differs from its reviewed bytes')
    git('diff', '--cached', '--quiet', '--', *FILES)
    flags = ['--whitespace=error'] + ['--include=' + name for name in FILES]
    git('apply', '--check', *flags, str(PATCH))
    git('apply', *flags, str(PATCH))
    if state(root) != AFTER:
        raise ValueError('unexpected post-apply contents')
    print('vsync-poll: applied')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('display_tree', type=Path)
    try:
        apply(parser.parse_args().display_tree)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit('vsync-poll: ' + str(error))
