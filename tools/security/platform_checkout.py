#!/usr/bin/env python3
"""Offline comparison of representative source metadata, not security certification."""
import argparse
import datetime
import json
from pathlib import Path
import re
from urllib.parse import urlsplit
import xml.etree.ElementTree as ET

SNAPSHOT = {
    'build/make': ('LineageOS/android_build', 'ec4184bcd771e59d3d108115507587444697be38'),
    'frameworks/base': ('LineageOS/android_frameworks_base', '3676eb651a39b95dda31807c3af644fedc9fe7ce'),
    'frameworks/av': ('LineageOS/android_frameworks_av', '2249502baca0d418758e1f3d976e7ba97a5b92e6'),
    'bionic': ('LineageOS/android_bionic', 'a89c3af2a973f626d6f978dc429120d57010c244'),
    'system/core': ('LineageOS/android_system_core', '1dd6bab94356caa929a505fe5059954536b21a0a'),
    'vendor/lineage': ('LineageOS/android_vendor_lineage', '1ba731fd8896fcff3fc31291317ac9c9567240bd'),
}
MANIFEST_COMMIT = 'cbe1696822ac0165e00c64b89af3dc3190204893'
UPSTREAM_DECLARED_SPL = '2025-03-05'
SHA = re.compile(r'[0-9a-f]{40}', re.I)


def unique(items, key, val):
    if not val:
        return None
    matches = [item for item in items if item.get(key) == val]
    return matches[0] if len(matches) == 1 else None


def official_fetch(fetch, official_origin=False):
    if not fetch:
        return None
    # The official manifest uses '..' relative to its own GitHub repository.
    # Only an owner who verified that origin may opt in to this resolution.
    if fetch in ('..', '../'):
        return True if official_origin else None
    try:
        u = urlsplit(fetch)
        if not u.scheme:
            return None
        if u.username is not None or u.password is not None or u.query or u.fragment:
            return None
        return u.scheme == 'https' and u.netloc == 'github.com' and u.path in ('', '/')
    except ValueError:
        return None


def compare_manifest(xml, official_origin=False):
    if re.search(r'<!\s*(?:DOCTYPE|ENTITY)', xml, re.I):
        raise ValueError('unsupported manifest declaration')
    root = ET.fromstring(xml)
    unexpanded = ('include', 'extend-project', 'remove-project', 'submanifest')
    if root.tag != 'manifest' or any(e.tag in unexpanded for e in root):
        raise ValueError('expected flat effective manifest')
    defaults = root.findall('default')
    if len(defaults) > 1 or any(p.findall('project') for p in root.findall('project')):
        raise ValueError('ambiguous or nested manifest')
    default = defaults[0].attrib if defaults else {}
    projects = root.findall('project')
    rows = {}
    for path, (name, revision) in SNAPSHOT.items():
        p = unique(projects, 'path', path)
        # A project without an explicit path uses its full repository name as path.
        if p is None:
            rows[path] = 'UNKNOWN'
            continue
        remote = unique(root.findall('remote'), 'name', p.get('remote', default.get('remote')))
        fetch = official_fetch(remote.get('fetch'), official_origin) if remote is not None else None
        rev = p.get('revision')
        if rev is None and remote is not None:
            rev = remote.get('revision')
        if rev is None:
            rev = default.get('revision')
        full_sha = bool(rev and SHA.fullmatch(rev))
        if ((p.get('name') and p.get('name') != name) or fetch is False or
                (full_sha and rev.lower() != revision)):
            rows[path] = 'DIFFERENT'
        elif fetch is True and p.get('name') == name and full_sha and rev.lower() == revision:
            rows[path] = 'EXACT'
        else:
            rows[path] = 'UNKNOWN'
    return rows


def read_declared_spl(text):
    values = re.findall(r'^\s*PLATFORM_SECURITY_PATCH\s*:?=\s*(\d{4}-\d{2}-\d{2})\s*(?:#.*)?$', text, re.M)
    if len(values) != 1:
        return None
    try:
        return datetime.date.fromisoformat(values[0]).isoformat()
    except ValueError:
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('manifest', type=Path)
    parser.add_argument('--version-defaults', type=Path)
    parser.add_argument('--confirmed-official-manifest-origin', action='store_true',
                        help='owner verified manifest origin is official https://github.com/LineageOS/android')
    args = parser.parse_args()
    try:
        rows = compare_manifest(args.manifest.read_text(), args.confirmed_official_manifest_origin)
        declared = read_declared_spl(args.version_defaults.read_text()) if args.version_defaults else None
    except (OSError, UnicodeError, ET.ParseError, ValueError):
        parser.error('could not read flat effective manifest or version file')
    print(json.dumps({'snapshot_observed': '2026-12-24', 'snapshot_manifest_commit': MANIFEST_COMMIT,
                      'representative_projects': rows, 'upstream_declared_spl': UPSTREAM_DECLARED_SPL,
                      'local_literal_declared_spl': declared, 'security_coverage': 'NOT_ASSESSED'}, indent=2))


if __name__ == '__main__':
    main()
