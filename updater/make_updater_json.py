#!/usr/bin/env python3
"""Write the LineageOS Updater JSON for one talkman TWRP package (host only, run with python3 -I).

  python3 -I make_updater_json.py PACKAGE.zip --url-base https://HOST/PATH/ [--out talkman.json]

Serve the JSON at the URL set in system.prop `lineage.updater.uri`
(https://HOST/PATH/{device}/{type}/{incr}; the Updater substitutes talkman, UNOFFICIAL and the
incremental) and the ZIP at URL-BASE + file name. Fields as the Updater parses them:
datetime (= the package's post-timestamp, must be newer than ro.build.date.utc on the phone),
filename, id (sha256), romtype, size, url, version.
The Updater installs through the recovery command (block map in /cache); TWRP in /recovery
handles it, and the package's whole-file signature verifies against otacerts (testkey).
"""
import argparse
import hashlib
import json
import os
import sys
import zipfile


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('package')
    ap.add_argument('--url-base', required=True)
    ap.add_argument('--out', default='talkman.json')
    a = ap.parse_args()
    with zipfile.ZipFile(a.package) as z:
        meta = dict(line.split('=', 1) for line in
                    z.read('META-INF/com/android/metadata').decode().splitlines() if '=' in line)
    if meta.get('pre-device') != 'talkman':
        sys.exit('package is not for talkman: pre-device=%s' % meta.get('pre-device'))
    h = hashlib.sha256()
    with open(a.package, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    name = os.path.basename(a.package)
    entry = dict(datetime=int(meta['post-timestamp']), filename=name, id=h.hexdigest(),
                 romtype='UNOFFICIAL', size=os.path.getsize(a.package),
                 url=a.url_base.rstrip('/') + '/' + name, version='19.1')
    with open(a.out, 'w') as f:
        json.dump(dict(response=[entry]), f, indent=2)
        f.write('\n')
    print(json.dumps(entry, indent=2))


if __name__ == '__main__':
    main()
