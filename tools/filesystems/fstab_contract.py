#!/usr/bin/env python3
"""Offline narrow fstab delta check. Never mounts, formats, or modifies a device."""
import argparse
from pathlib import Path

ALTERNATIVE = {'/system': 'erofs', '/vendor': 'erofs', '/data': 'f2fs'}
# These ext4-specific mount options can be dropped on a different filesystem.
# Generic flags, fs_mgr policy, and every unselected row remain unchanged.
EXT4_ONLY = {'barrier=1', 'inode_readahead_blks=8', 'data=ordered',
             'nomblk_io_submit', 'noauto_da_alloc'}


def parse(text):
    rows = {}
    for line in text.splitlines():
        parts = line.split('#', 1)[0].split()
        if not parts:
            continue
        if len(parts) != 5:
            raise ValueError('expected five fstab columns')
        src, dest, kind, opts, fs_mgr = parts
        key = (src, dest)
        if key in rows:
            raise ValueError('duplicate fstab entry')
        rows[key] = kind, opts, fs_mgr
    return rows


def compare(base, candidate, alternatives):
    if any(ALTERNATIVE.get(k) != v for k, v in alternatives.items()):
        return ['unsupported target filesystem profile']
    try:
        a, b = parse(base), parse(candidate)
    except ValueError as exc:
        return [str(exc)]
    if a.keys() != b.keys():
        return ['partition source/target rows differ']
    errors = []
    for dest in alternatives:
        if sum(k[1] == dest for k in a) != 1:
            errors.append(f'{dest}: expected one baseline row')
    for key in a:
        dest = key[1]
        if dest not in alternatives:
            if a[key] != b[key]:
                errors.append(f'{dest}: nonselected row changed')
            continue
        old_type, old_opts, old_mgr = a[key]
        new_type, new_opts, new_mgr = b[key]
        if old_type != 'ext4' or new_type != alternatives[dest]:
            errors.append(f'{dest}: wrong filesystem selection')
        old_set, new_set = set(old_opts.split(',')), set(new_opts.split(','))
        mgr_before, mgr_after = set(old_mgr.split(',')), set(new_mgr.split(','))
        if not old_set - EXT4_ONLY <= new_set or not new_set <= old_set:
            errors.append(f'{dest}: mount option contract changed')
        if new_type == 'erofs':
            if 'ro' not in new_set or 'rw' in new_set:
                errors.append(f'{dest}: expected read-only mount')
            allowed_mgr = mgr_before - {'check'}
            if not allowed_mgr <= mgr_after or not mgr_after <= mgr_before:
                errors.append(f'{dest}: filesystem-manager policy changed')
        elif mgr_before != mgr_after:
            errors.append(f'{dest}: filesystem-manager policy changed')
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--data-f2fs', action='store_true')
    parser.add_argument('--system-erofs', action='store_true')
    parser.add_argument('--vendor-erofs', action='store_true')
    args = parser.parse_args()
    targets = {k: v for k, v in ALTERNATIVE.items() if
               {'/data': args.data_f2fs, '/system': args.system_erofs,
                '/vendor': args.vendor_erofs}[k]}
    try:
        errors = compare(args.baseline.read_text(), args.candidate.read_text(), targets)
    except (OSError, UnicodeError):
        parser.error('could not read supplied fstab text')
    if errors:
        for error in errors:
            print('DIFFERENT:', error)
        return 1
    print('MATCH: narrow source/target and mount-policy delta only; runtime support NOT_ASSESSED')
    return 0

if __name__ == '__main__':
    raise SystemExit(main())
