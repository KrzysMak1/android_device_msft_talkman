#!/usr/bin/env python3
"""Prepare one GitHub release of the talkman ROM (host only, run with python3 -I).

  python3 -I make_updater_json.py --tag 19.1-20270115 --out DIR PACKAGE.zip [PACKAGE.zip ...]

Give the packages of all variants together. For each one the tool writes
talkman-19.1-VARIANT.json, the list that phones with that variant download from
releases/latest/download/ (see variant.mk). It refuses anything that would leave phones
without the update or offer them a wrong one, and prints the gh command for a draft.
It uploads nothing.
"""
import argparse
import hashlib
import json
import os
import re
import sys
import urllib.error
import urllib.request
import zipfile

REPO = 'KrzysMak1/android_device_msft_talkman'
VERSION = '19.1'
VARIANTS = [f + '-' + s for f in ('ext4', 'erofs', 'f2fs', 'erofs-f2fs')
            for s in ('microg', 'vanilla', 'gms')]
MAX_SIZE = 2 << 30          # GitHub refuses release files of 2 GiB and more
# SHA-256 of the public AOSP test certificate (DER). Anyone can sign with this key.
TESTKEY = 'a40da80a59d170caa950cf15c18c454d47a39b26989d8b640ecd745ba71bf5dc'


class Refused(Exception):
    pass


def need(ok, text):
    if not ok:
        raise Refused(text)


def cert_sha(pem):
    import base64
    body = re.search(rb'-----BEGIN CERTIFICATE-----(.*?)-----END', pem, re.S)
    need(body, 'the package has no readable signing certificate')
    return hashlib.sha256(base64.b64decode(b''.join(body.group(1).split()))).hexdigest()


def read_package(path):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        meta = dict(line.split('=', 1) for line in
                    z.read('META-INF/com/android/metadata').decode().splitlines() if '=' in line)
        script = z.read('META-INF/com/google/android/updater-script').decode()
        need('META-INF/com/android/otacert' in names, '%s is not signed' % path)
        cert = cert_sha(z.read('META-INF/com/android/otacert'))
        signed = b'signed by SignApk' in z.comment
    need(signed, '%s has no whole-file signature' % path)
    need(meta.get('pre-device', '').strip() == 'talkman', '%s is not for talkman' % path)
    need(meta.get('ota-type', '').strip() == 'BLOCK', '%s is not a full block package' % path)
    need(not meta.get('pre-build'), '%s is incremental' % path)
    found = re.findall(r'^ui_print\("Variant: ([a-z0-9-]+)"\);', script, re.M)
    need(len(found) == 1 and found[0] in VARIANTS, '%s names no known variant' % path)
    size = os.path.getsize(path)
    need(size < MAX_SIZE, '%s is too large for a GitHub release' % path)
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 22), b''):
            h.update(chunk)
    return dict(path=path, variant=found[0], time=int(meta['post-timestamp']), cert=cert,
                size=size, sha=h.hexdigest(), name=os.path.basename(path))


def published(repo, variant):
    """The list users see now, or None when there is no release yet."""
    url = 'https://github.com/%s/releases/latest/download/talkman-%s-%s.json' % (repo, VERSION, variant)
    try:
        with urllib.request.urlopen(url, timeout=30) as r:
            return json.load(r)['response']
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise


def latest_release(repo):
    """Tag of the release that releases/latest/ points to, or None."""
    with urllib.request.urlopen('https://github.com/%s/releases/latest' % repo, timeout=30) as r:
        m = re.search(r'/releases/tag/([^/?]+)$', r.geturl())
    return m.group(1) if m else None


def check_latest(tag, old, no_lists_yet=False):
    # Another release (for example of Android 24) marked as latest hides the 19.1 lists from the
    # phones. Then there is also nothing to compare with, so do not go on silently.
    need(tag is None or no_lists_yet or any(old.values()),
         'the latest GitHub release (%s) has no 19.1 update lists; mark the last 19.1 release as latest '
         'first, or pass --no-lists-yet when no 19.1 release had them' % tag)


def check_set(packages, old, allow_testkey=False, allow_missing=False):
    seen = [p['variant'] for p in packages]
    need(len(set(seen)) == len(seen), 'two packages have the same variant')
    need(len({p['name'] for p in packages}) == len(packages), 'two packages have the same file name')
    need(len({p['cert'] for p in packages}) == 1, 'the packages are signed with different keys')
    need(allow_testkey or packages[0]['cert'] != TESTKEY,
         'signed with the public AOSP test key; use your own release key')
    for p in packages:
        for entry in old.get(p['variant']) or []:
            need(p['time'] > entry['datetime'],
                 '%s: build date is not newer than the published one, phones would ignore it' % p['name'])
            need(entry.get('cert', p['cert']) == p['cert'],
                 '%s: signed with another key than the published release, phones would refuse it' % p['name'])
    gone = sorted(v for v, e in old.items() if e and v not in seen)
    need(allow_missing or not gone,
         'published variants missing from this release, their users would get no update: ' + ', '.join(gone))


def entry(p, repo, tag):
    # "cert" is ignored by the Updater; the next release is compared with it.
    return dict(datetime=p['time'], filename=p['name'], id=p['sha'], romtype='UNOFFICIAL', size=p['size'],
                url='https://github.com/%s/releases/download/%s/%s' % (repo, tag, p['name']),
                version=VERSION, cert=p['cert'])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('packages', nargs='+')
    ap.add_argument('--tag', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--repo', default=REPO)
    ap.add_argument('--allow-testkey', action='store_true', help='local trials only')
    ap.add_argument('--allow-missing', action='store_true', help='a published variant ends here')
    ap.add_argument('--no-lists-yet', action='store_true', help='first release with update lists')
    ap.add_argument('--offline', action='store_true', help='local trials only: skip the published lists')
    a = ap.parse_args()
    try:
        need(re.fullmatch(r'[A-Za-z0-9._-]+', a.tag), 'bad tag')
        packages = [read_package(p) for p in a.packages]
        for p in packages:
            need(re.fullmatch(r'[A-Za-z0-9._-]+', p['name']), 'GitHub would rename %s' % p['name'])
        old = {} if a.offline else {v: published(a.repo, v) for v in VARIANTS}
        if not a.offline:
            check_latest(latest_release(a.repo), old, a.no_lists_yet)
        check_set(packages, old, a.allow_testkey, a.allow_missing)
    except (Refused, KeyError, zipfile.BadZipFile) as e:
        sys.exit('REFUSED: %s' % e)
    os.makedirs(a.out, exist_ok=True)
    files = []
    for p in packages:
        out = os.path.join(a.out, 'talkman-%s-%s.json' % (VERSION, p['variant']))
        with open(out, 'w') as f:
            json.dump(dict(response=[entry(p, a.repo, a.tag)]), f, indent=2)
            f.write('\n')
        files += [p['path'], out]
        print('%-20s %s  %d MiB' % (p['variant'], p['name'], p['size'] >> 20))
    sums = os.path.join(a.out, 'SHA256SUMS')
    with open(sums, 'w') as f:
        f.writelines('%s  %s\n' % (p['sha'], p['name']) for p in packages)
    print('\nCreate a draft. Phones see nothing until you publish it; keep "Set as the latest release" on.\n')
    print(' '.join(['gh release create', a.tag, '--repo', a.repo, '--target lineage-19.1 --draft',
                    '--title', a.tag] + files + [sums]))


if __name__ == '__main__':
    main()
