#!/usr/bin/env python3
"""Offline narrow fstab delta check. Never mounts, formats, or modifies a device."""
import argparse
from pathlib import Path

ALTERNATIVE = {'/system': 'erofs', '/vendor': 'erofs', '/data': 'f2fs'}
# These ext4-specific mount options must be removed on a different filesystem.
# Generic flags, fs_mgr policy, and every unselected row remain unchanged.
EXT4_ONLY = {'barrier=1', 'inode_readahead_blks=8', 'data=ordered',
             'nomblk_io_submit', 'noauto_da_alloc', 'errors=panic'}
TALKMAN_PARTITION_PATH = '/dev/block/platform/soc.0/f9824900.sdhci/by-name/'
HISTORICAL_SYSTEM_VERIFY = 'verify=' + TALKMAN_PARTITION_PATH + 'metadata'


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


def compare(base, candidate, alternatives, *, verified_system_erofs=False,
            verified_system_vendor_erofs=False):
    if any(ALTERNATIVE.get(k) != v for k, v in alternatives.items()):
        return ['unsupported target filesystem profile']
    if verified_system_erofs and verified_system_vendor_erofs:
        return ['choose exactly one verified declaration profile']
    if verified_system_vendor_erofs and alternatives != {'/system': 'erofs', '/vendor': 'erofs'}:
        return ['verified user dual EROFS requires both system and vendor only']
    if verified_system_erofs and alternatives != {'/system': 'erofs'}:
        return ['verified user EROFS is a separate system-only profile']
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
        if new_set != old_set - EXT4_ONLY:
            errors.append(f'{dest}: mount option contract changed')
        if new_type == 'erofs':
            if 'ro' not in new_set or 'rw' in new_set:
                errors.append(f'{dest}: expected read-only mount')
            allowed_mgr = mgr_before - {'check'}
            historical = {flag for flag in mgr_before if flag.startswith('verify=')}
            if verified_system_erofs or verified_system_vendor_erofs:
                # Explicit Android 12L declaration-only syntax review.
                # Current fs_mgr recognizes the standalone verify flag, not
                # historical argument-bearing syntax; no other flag changes.
                if (key[0] != TALKMAN_PARTITION_PATH + dest[1:] or
                        historical != {HISTORICAL_SYSTEM_VERIFY} or
                        'verify' in mgr_before or
                        not {'wait', 'first_stage_mount'} <= mgr_before):
                    errors.append(f'{dest}: outside selected verified user profile')
                allowed_mgr = (allowed_mgr - historical) | {'verify'}
            elif historical:
                errors.append(f'{dest}: historical verify requires a separately qualified profile')
            if mgr_after != allowed_mgr:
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
    parser.add_argument('--verified-system-erofs', action='store_true',
                        help='explicit verified user system-only syntax review; no activation')
    parser.add_argument('--verified-system-vendor-erofs', action='store_true',
                        help='explicit verified user dual syntax review; no activation')
    args = parser.parse_args()
    targets = {k: v for k, v in ALTERNATIVE.items() if
               {'/data': args.data_f2fs, '/system': args.system_erofs or args.verified_system_erofs or args.verified_system_vendor_erofs,
                '/vendor': args.vendor_erofs or args.verified_system_vendor_erofs}[k]}
    try:
        errors = compare(args.baseline.read_text(), args.candidate.read_text(), targets,
                         verified_system_erofs=args.verified_system_erofs,
                         verified_system_vendor_erofs=args.verified_system_vendor_erofs)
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
