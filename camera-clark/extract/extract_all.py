#!/usr/bin/env python3
"""Collect the files of the clark camera family from sources you obtain yourself.

Writes vendor/msft/talkman-camera-clark/ and, inside camera-clark/, the generated tables and the
lineage-19.1 camera binaries (gitignored). The pinned vendor/msft/talkman project is not touched.
Normally started through extract-all.sh. Python 3 standard library, no network. External tool:
7z (7-Zip) for disk images. The package "unicorn" is needed for some Windows tables.

Every produced file is checked against sha256-manifest.txt before it is installed.
"""
import argparse
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import winfw  # noqa: E402
import wintables  # noqa: E402

DEVICE = os.path.dirname(HERE)
# DEVICE is device/msft/talkman/camera-clark, four levels below the Android root.
ANDROID_ROOT = os.path.abspath(os.path.join(DEVICE, '..', '..', '..', '..'))
DEVICE_DIR = [DEVICE]    # --device-dir may replace it (used to verify against another tree)
DEFAULT_OUT = os.path.join(ANDROID_ROOT, 'vendor', 'msft', 'talkman-camera-clark', 'proprietary')

# group -> what the user must supply
CLARK = '--clark <TheMuppets/proprietary_vendor_motorola checkout, lineage-17.1 e7d7ee73>'
GROUPS = {
    'clark': CLARK,
    'clark-patched': CLARK,
    'camera-modified': CLARK + ' (patchers/ rebuild the camera changes)',
    'lumia': '--lumia <folder or image with the files of your own Lumia 950>',
    'lcm': '--lumia (camera tuning files first) and the Python package "unicorn"',
    'talkman19': '--talkman19 <your lineage-19.1 android_device_msft_talkman checkout>',
    'vendor-tree': '(makefiles copied from extract/vendor-tree/)',
}


# ------------------------------------------------------------------ manifest


class Row:
    def __init__(self, sha, size, group, path, source):
        self.sha, self.size, self.group, self.path, self.source = sha, int(size), group, path, source

    def target(self, out):
        if self.path.startswith('@device/'):
            return os.path.join(DEVICE_DIR[0], self.path[8:])
        if self.path.startswith('@vendor/'):
            # makefiles of vendor/msft/talkman-camera-clark/ (the folder that holds proprietary/)
            return os.path.join(os.path.dirname(os.path.abspath(out)), self.path[8:])
        if self.path.startswith('@extract/'):
            return os.path.join(HERE, self.path[9:])
        return os.path.join(out, self.path)


def load_manifest(path):
    rows = []
    with open(path) as f:
        for line in f:
            if line.startswith('#') or not line.strip():
                continue
            parts = line.rstrip('\n').split('\t')
            if len(parts) != 5:
                raise SystemExit('bad manifest line: ' + line[:80])
            rows.append(Row(*parts))
    return rows


def sha_of(path):
    return winfw.sha256_file(path)


def status_of(row, out):
    t = row.target(out)
    if not os.path.isfile(t):
        return 'missing'
    return 'ok' if sha_of(t) == row.sha else 'wrong'


# ------------------------------------------------------------------ installing


class Ctx:
    def __init__(self, args, rows):
        self.args = args
        self.out = os.path.abspath(args.out)
        self.rows = rows
        self.notes = []          # human messages (problems met while producing)
        self.refused = {}        # path -> sha that was produced but did not match

    def note(self, msg):
        self.notes.append(msg)
        print('  note: ' + msg)

    def install(self, row, data=None, src_path=None):
        """Write one file if its hash matches the manifest. Returns True when installed."""
        if data is None:
            with open(src_path, 'rb') as f:
                data = f.read()
        got = hashlib.sha256(data).hexdigest()
        if got != row.sha and not self.args.allow_mismatch:
            self.refused[row.path] = got
            return False
        t = row.target(self.out)
        os.makedirs(os.path.dirname(t), exist_ok=True)
        tmp = t + '.part'
        with open(tmp, 'wb') as f:
            f.write(data)
        os.chmod(tmp, 0o755 if row.path.startswith(('bin/', 'vendor/bin/')) else 0o644)
        os.replace(tmp, t)
        return True

    def todo(self, *groups):
        """Rows of the given groups that are not yet correct."""
        return [r for r in self.rows if r.group in groups and status_of(r, self.out) != 'ok']


def first_existing(root, options):
    for o in options:
        p = os.path.join(root, o)
        if os.path.isfile(p):
            return p
    return None


# --------------------------------------------------------------------- clark


def stage_clark(ctx, root):
    rows = ctx.todo('clark', 'clark-patched')
    if not rows:
        print('[clark] nothing to do')
        return
    root = os.path.abspath(root)
    print('[clark] %d files to copy from %s' % (len(rows), os.path.basename(root)))
    for r in rows:
        rel = r.source.split('+')[0]          # clark/proprietary/vendor/lib/x.so
        f = first_existing(root, [rel, rel[len('clark/'):], rel[len('clark/proprietary/'):]])
        if not f:
            continue
        data = open(f, 'rb').read()
        if r.group == 'clark-patched':
            data = run_script_patch(ctx, data, r.source.split('+script:')[1])
            if data is None:
                continue
        ctx.install(r, data=data)


def stage_camera_modified(ctx, root):
    """Pristine Clark file -> patchers/<name>.py -> the camera-modified file of the ROM."""
    import importlib.util
    rows = ctx.todo('camera-modified')
    if not rows:
        print('[camera-modified] nothing to do')
        return
    root = os.path.abspath(root)
    print('[camera-modified] %d files to patch from the Clark checkout' % len(rows))
    for r in rows:
        rel = r.source.split('+')[0]
        f = first_existing(root, [rel, rel[len('clark/'):], rel[len('clark/proprietary/'):]])
        script = os.path.join(HERE, 'patchers', os.path.basename(r.path).replace('.so', '') + '.py')
        if not f or not os.path.isfile(script):
            continue
        spec = importlib.util.spec_from_file_location('patcher_' + os.path.basename(script)[:-3], script)
        try:
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            with open(f, 'rb') as fh:
                data = mod.patch(fh.read())
        except Exception as e:  # engine.PatchError, or a damaged patcher
            ctx.note('camera patcher for %s refused its input (wrong Clark revision?): %s' % (r.path, e))
            continue
        ctx.install(r, data=data)


def run_script_patch(ctx, data, name):
    script = {'getparm': os.path.join(DEVICE, 'compat', 'patch_getparm_dispatch.py')}[name]
    if not os.path.isfile(script):
        ctx.note('patch script missing: ' + script)
        return None
    with tempfile.TemporaryDirectory() as td:
        src = os.path.join(td, 'in.so')
        open(src, 'wb').write(data)
        res = subprocess.run([sys.executable, '-I', script, src], capture_output=True, text=True)
        if res.returncode != 0:
            ctx.note('camera patch "%s" refused this file (wrong Clark revision?): %s' % (name, res.stderr.strip()[:120]))
            return None
        return open(src, 'rb').read()


# -------------------------------------------------------------------- lumia


def read_package_member(path, member):
    """Bytes of `member` from an .appx / .appxbundle (zip files), or None."""
    import io
    if not zipfile.is_zipfile(path):
        return None
    with zipfile.ZipFile(path) as zf:
        try:
            return zf.read(member)
        except KeyError:
            pass
        for name in zf.namelist():
            if name.lower().endswith(('.appx', '.msix')):
                try:
                    with zipfile.ZipFile(io.BytesIO(zf.read(name))) as inner:
                        return inner.read(member)
                except (KeyError, zipfile.BadZipFile):
                    continue
    return None


def stage_lumia(ctx, paths):
    rows = ctx.todo('lumia')
    if not rows:
        print('[lumia] nothing to do')
        return
    work = os.path.join(ctx.args.work, 'lumia')
    ws = winfw.WindowsSource(cache=os.path.join(work, 'unwof'))
    wanted = set()
    for r in rows:
        k = r.source.split(':')
        if k[0] == 'win':
            wanted.update((k[3] if k[1] == 'table' else k[2]).split('|'))
    wanted.update(['104541*.dcc'] if any(r.source.startswith('win:ois') for r in rows) else [])
    for p in paths:
        p = os.path.abspath(p)
        if os.path.isdir(p):
            print('[lumia] indexing folder %s ...' % os.path.basename(p))
            ws.add_dir(p)
        elif os.path.isfile(p):
            dest = os.path.join(work, os.path.basename(p) + '.out')
            if 'modem' in os.path.basename(p).lower():
                print('[lumia] unpacking modem image %s with 7z ...' % os.path.basename(p))
                winfw.unpack_with_7z(p, dest, ['*'])
            else:
                print('[lumia] searching disk image %s with 7z ...' % os.path.basename(p))
                winfw.unpack_with_7z(p, dest, sorted(wanted))
            ws.add_dir(dest)
        else:
            ctx.note('--lumia path not found: ' + p)
    print('[lumia] %d candidate files indexed' % len(ws))
    ois = None
    for r in rows:
        k = r.source.split(':')
        data = None
        if k[1] == 'copy':
            f = ws.find(k[2], r.sha)
            data = open(f, 'rb').read() if f else None
        elif k[1] == 'slice':
            # win:slice:<file>|<fallback file>:<offset>:<length> - a block of a Windows file
            for name in k[2].split('|'):
                f = ws.find(name)
                if not f:
                    continue
                raw = open(f, 'rb').read()
                cand = raw[int(k[3]):int(k[3]) + int(k[4])]
                if hashlib.sha256(cand).hexdigest() == r.sha:
                    data = cand
                    break
        elif k[1] == 'appx':
            # win:appx:<package>:<path inside the package> - the .appx is a zip file; an .appxbundle is a
            # zip of .appx files, so the path is looked up in every package inside it as well
            f = ws.find(k[2])
            data = read_package_member(f, k[3]) if f else None
        elif k[1] == 'table':
            # win:table:<generator in wintables.py>:<file>|<file> - a C header with tables read from Windows files
            files = [ws.find(n) for n in k[3].split('|')]
            if all(files):
                try:
                    data = wintables.GENERATORS[k[2]](*[open(f, 'rb').read() for f in files])
                except ImportError:
                    ctx.note('%s: the Python package "unicorn" is missing. Install it with: '
                             'python3 -m pip install --target camera-clark/extract/.pylib unicorn   (then run again)' % r.path)
                except (ValueError, RuntimeError, struct.error, IndexError) as e:
                    ctx.note('%s: %s' % (r.path, e))
        elif k[1] == 'ois':
            if ois is None:
                ois = {}
                for d in ws.find_glob(r'104541\d\d\.dcc'):
                    res = winfw.extract_ois_from_dcc(open(d, 'rb').read())
                    if res:
                        ois.setdefault(res[0], res[1])
            data = ois.get(k[2])
        elif k[1] == 'pemap':
            f = ws.find(k[2])
            if f:
                raw = open(f, 'rb').read()
                for variant in ('full', 'trim'):
                    try:
                        cand = winfw.pe_map(raw, variant)
                        base = winfw.PE_REBASE.get(k[2].lower())
                        if base is not None:
                            cand = winfw.pe_rebase(cand, base)
                    except (ValueError, IndexError):
                        break
                    if hashlib.sha256(cand).hexdigest() == r.sha:
                        data = cand
                        break
        if data is not None:
            ctx.install(r, data=data)
    shutil.rmtree(work, ignore_errors=True) if not ctx.args.keep_work else None


# ----------------------------------------------------------------------- lcm


def stage_lcm(ctx):
    """camera-clark/windows_color/windows-{rear,front}-color.lcm: colour tables computed from your phone's files.

    The original Microsoft code of qccamcore8992.sys (windows-iq-mapped.bin) runs on this PC in the
    Unicorn CPU emulator and reads the camera tuning file (windows-rear.dcc / windows-front.dcc).
    About one minute per table. See extract/lcmgen.py.
    """
    rows = ctx.todo('lcm')
    if not rows:
        print('[lcm] nothing to do')
        return
    by_path = {r.path: r for r in ctx.rows}
    iq = by_path.get('vendor/etc/camera/windows-iq-mapped.bin')
    pending = []
    for r in rows:
        which = r.source.split(':')[1]                  # lcm:rear / lcm:front
        dcc = by_path.get('vendor/etc/camera/windows-%s.dcc' % which)
        if not (iq and dcc and status_of(iq, ctx.out) == 'ok' and status_of(dcc, ctx.out) == 'ok'):
            ctx.note('lcm: %s needs windows-iq-mapped.bin and windows-%s.dcc first (give --lumia, see docs/port/camera.md)'
                     % (os.path.basename(r.path), which))
            continue
        pending.append((r, which, iq, dcc))
    if not pending:
        return
    try:
        import lcmgen
        import unicorn  # noqa: F401
    except ImportError:
        ctx.note('lcm: the Python package "unicorn" is missing. Install it with: '
                 'python3 -m pip install --target camera-clark/extract/.pylib unicorn   (then run again)')
        return
    for r, which, iq, dcc in pending:
        print('[lcm] computing %s (about one minute) ...' % os.path.basename(r.path))
        with open(iq.target(ctx.out), 'rb') as f:
            image = f.read()
        with open(dcc.target(ctx.out), 'rb') as f:
            tuning = f.read()
        try:
            data = lcmgen.make_lcm(image, tuning, 0 if which == 'rear' else 1)
        except (RuntimeError, ValueError) as e:
            ctx.note('lcm: %s could not be computed: %s' % (os.path.basename(r.path), e))
            continue
        ctx.install(r, data=data)


# ---------------------------------------------------------------- vendor tree


def stage_vendor_tree(ctx):
    """Makefiles and wrapper sources of vendor/msft/talkman-camera-clark/ (no blobs)."""
    for r in ctx.todo('vendor-tree'):
        f = os.path.join(HERE, r.source)
        if os.path.isfile(f):
            ctx.install(r, src_path=f)


# ------------------------------------------------------------------ talkman19


def stage_talkman19(ctx, root):
    """Camera binaries and Motorola-derived tables that are only in the lineage-19.1 device tree."""
    root = os.path.abspath(root)
    for r in ctx.todo('talkman19'):
        f = os.path.join(root, r.source)
        if os.path.isfile(f):
            ctx.install(r, src_path=f)


# ------------------------------------------------------------------- report


def report(ctx, rows, producing):
    out = ctx.out
    by = {}
    for r in rows:
        by.setdefault(r.group, []).append((r, status_of(r, out)))
    lines, bad_required = [], 0
    lines.append('%-17s %6s %6s %6s   %s' % ('group', 'OK', 'WRONG', 'MISSING', 'source to supply'))
    for g in sorted(by):
        items = by[g]
        n_ok = sum(1 for _r, s in items if s == 'ok')
        n_w = sum(1 for _r, s in items if s == 'wrong')
        n_m = sum(1 for _r, s in items if s == 'missing')
        hint = GROUPS.get(g, '?')
        lines.append('%-17s %6d %6d %6d   %s' % (g, n_ok, n_w, n_m, '' if n_w + n_m == 0 else hint))
        bad_required += n_w + n_m
    lines.append('')
    detail = []
    for g in sorted(by):
        for r, s in by[g]:
            if s == 'ok':
                continue
            if r.path in ctx.refused:
                detail.insert(0, '[REFUSED] %-15s %s (your source file has hash %s..., expected %s...; '
                                 'wrong version of the source, NOT installed)' % (g, r.path, ctx.refused[r.path][:12], r.sha[:12]))
                continue
            tag = 'WRONG  ' if s == 'wrong' else 'MISSING'
            extra = ' (file on disk has another hash; expected %s...)' % r.sha[:12] if s == 'wrong' else ''
            detail.append('[%s] %-15s %s%s' % (tag, g, r.path, extra))
    total = len(rows)
    ok = sum(1 for g in by for _r, s in by[g] if s == 'ok')
    print()
    print('=' * 72)
    print(' RESULT: %d of %d files are present with the correct hash' % (ok, total))
    print('=' * 72)
    print('\n'.join(lines))
    if detail:
        shown = detail[:40]
        print('Problems (%d):' % len(detail))
        print('\n'.join('  ' + d for d in shown))
        if len(detail) > len(shown):
            print('  ... %d more, full list in %s' % (len(detail) - len(shown), ctx.args.report))
    with open(ctx.args.report, 'w') as f:
        f.write('\n'.join(lines) + '\n\n' + '\n'.join(detail) + '\n')
    print()
    if bad_required == 0:
        print('All files OK. Build with TALKMAN_CAMERA_FAMILY=clark.')
        return 0
    print('Not finished. Run again with the missing source(s):')
    for n in sorted({GROUPS.get(r.group, '?') for r in rows if status_of(r, out) != 'ok'}):
        print('   ' + n)
    return 2


# ---------------------------------------------------------------------- main


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--clark', metavar='DIR', help='checkout of TheMuppets/proprietary_vendor_motorola (lineage-17.1, e7d7ee73)')
    ap.add_argument('--lumia', metavar='PATH', action='append', default=[],
                    help='folder with files copied from your Lumia 950, or an NTFS/FAT image (can be repeated)')
    ap.add_argument('--talkman19', metavar='DIR', help='your lineage-19.1 android_device_msft_talkman checkout')
    ap.add_argument('--device-dir', metavar='DIR', help='camera-clark folder that receives the @device/ files '
                    '(default: the folder this script belongs to)')
    ap.add_argument('--out', default=DEFAULT_OUT, help='destination (default: vendor/msft/talkman-camera-clark/proprietary)')
    ap.add_argument('--manifest', default=os.path.join(HERE, 'sha256-manifest.txt'))
    ap.add_argument('--verify-only', action='store_true', help='do not extract, only check the files in --out')
    ap.add_argument('--allow-mismatch', action='store_true', help='install files even if the hash differs (unsafe)')
    ap.add_argument('--work', default=os.path.join(HERE, '.work'), help='scratch folder')
    ap.add_argument('--keep-work', action='store_true')
    ap.add_argument('--report', default=os.path.join(HERE, 'last-report.txt'))
    args = ap.parse_args(argv)

    if args.device_dir:
        DEVICE_DIR[0] = os.path.abspath(args.device_dir)
    rows = load_manifest(args.manifest)
    ctx = Ctx(args, rows)
    print('Target folder: %s' % ctx.out)
    if not args.verify_only:
        if not (args.clark or args.lumia or args.talkman19):
            print('No source given. Use --verify-only to only check, or see --help.')
        os.makedirs(ctx.out, exist_ok=True)
        os.makedirs(args.work, exist_ok=True)
        try:
            if args.clark:
                stage_clark(ctx, args.clark)
                stage_camera_modified(ctx, args.clark)
            if args.talkman19:
                stage_talkman19(ctx, args.talkman19)
            if args.lumia:
                stage_lumia(ctx, args.lumia)
            stage_lcm(ctx)
            stage_vendor_tree(ctx)
        finally:
            if not args.keep_work:
                shutil.rmtree(args.work, ignore_errors=True)
    return report(ctx, rows, not args.verify_only)


if __name__ == '__main__':
    sys.exit(main())
