#!/usr/bin/env python3
"""Rebuild vendor/msft/talkman/proprietary/ from sources you obtain yourself.

Normally started through extract-all.sh. Python 3 standard library, no network, safe to run
with `python3 -I`. External tool: 7z (7-Zip) for disk images. The only extra Python package is
"unicorn" (needed for the two camera colour tables, group "lcm"; see docs/EXTRACT.md).

Every produced file is checked against sha256-manifest.txt before it is installed.
Running it twice is harmless: files that already match are left alone.
"""
import argparse
import hashlib
import json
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
ANDROID_ROOT = os.path.abspath(os.path.join(DEVICE, '..', '..', '..'))
IMS_INPUT = os.path.join(HERE, 'out', 'ims-input', 'ims.apk')
DEVICE_DIR = [DEVICE]    # --device-dir may replace it (used to verify against another tree)
DEFAULT_OUT = os.path.join(ANDROID_ROOT, 'vendor', 'msft', 'talkman', 'proprietary')
IMS_INPUT_SHA256 = '528f9d913aa5ca70cf8c64265ead893990d43fc41b8b386ffb6e6fbc4670936f'
BULLHEAD_ZIP_SHA256 = '79f532473db66f4a494229198d967601e104a4a2f7acbfa246ce512c43926f29'

# group -> (what the user must supply, producible by this script?)
GROUPS = {
    'bullhead': ('--bullhead <bullhead-opm3.171019.014-factory-79f53247.zip>', True),
    'bullhead-patched': ('--bullhead <bullhead-opm3.171019.014-factory-79f53247.zip>', True),
    'clark': ('--clark <TheMuppets/proprietary_vendor_motorola checkout>', True),
    'clark-patched': ('--clark <TheMuppets/proprietary_vendor_motorola checkout>', True),
    'community': ('--community <Android4Lumia950/android_vendor_msft_talkman checkout>', True),
    'lumia': ('--lumia <folder or image with the files of your own Lumia 950>', True),
    'lcm': ('--lumia (the camera tuning files are needed first) and the Python package "unicorn", see docs/EXTRACT.md', True),
    'lumia-appx': ('--lumia <folder or PROGRAMS partition holding CommonFiles/Xaps/displaysettings.appx> (only the Settings colour-profile pictures)', True),
    'wifi': ('--wifi <firmware-6.bin from linux-firmware, see sources.md>', True),
    'generated': ('--wifi <firmware-6.bin from linux-firmware, see sources.md>', True),
    'device': ('(copied from this device tree)', True),
    'ims-derived': ('--bullhead (video libs); ims.apk: see docs/EXTRACT.md "IMS"', True),
    'camera-modified': ('--clark <TheMuppets/proprietary_vendor_motorola checkout> (patchers/ rebuild the camera changes)', True),
    'unknown': ('bundled in extract/bundled/ (community ROM, see bundled/README.md)', True),
    'vendor-tree': ('(makefiles copied from extract/vendor-tree/)', True),
    'widevine-patched': ('--bullhead (the Widevine plugin is patched from the extracted file)', True),
    'stale': ('not needed', False),
}


# ------------------------------------------------------------------ manifest


class Row:
    def __init__(self, sha, size, group, path, source):
        self.sha, self.size, self.group, self.path, self.source = sha, int(size), group, path, source

    def target(self, out):
        if self.path.startswith('@device/'):
            return os.path.join(DEVICE_DIR[0], self.path[8:])
        if self.path.startswith('@vendor/'):
            # makefiles of vendor/msft/talkman/ (the folder that holds proprietary/)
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


# ------------------------------------------------------------------ bullhead


def stage_bullhead(ctx, path):
    rows = ctx.todo('bullhead', 'bullhead-patched')
    ims_apk = [r for r in ctx.rows if r.source == 'ims-port:apk']
    want_ims = any(status_of(r, ctx.out) != 'ok' for r in ims_apk) and not os.path.isfile(IMS_INPUT)
    if not rows and not want_ims:
        print('[bullhead] nothing to do')
        return
    path = os.path.abspath(path)
    work = os.path.join(ctx.args.work, 'bullhead')
    os.makedirs(work, exist_ok=True)
    need = {}
    for r in rows:
        img, p = r.source.split('+')[0].split(':/', 1)
        need.setdefault(img, []).append((r, '/' + p))
    if want_ims:
        need.setdefault('vendor.img', []).append((None, '/app/ims/ims.apk'))
    print('[bullhead] %d files to extract from %s' % (len(rows), ', '.join(sorted(need))))
    z = winfw.sevenzip()
    if not z:
        ctx.note('7z not found: install p7zip / 7zip (see docs/EXTRACT.md)')
        return
    # locate the sparse images
    imgs = {}
    inner = None
    if os.path.isdir(path):
        for n in need:
            for cand in (os.path.join(path, n), os.path.join(path, 'image', n)):
                if os.path.isfile(cand):
                    imgs[n] = cand
        for g in os.listdir(path):
            if g.startswith('image-') and g.endswith('.zip'):
                inner = os.path.join(path, g)
    elif zipfile.is_zipfile(path):
        zf = zipfile.ZipFile(path)
        names = zf.namelist()
        nested = [n for n in names if os.path.basename(n).startswith('image-') and n.endswith('.zip')]
        if nested:
            if os.path.getsize(path) > 500 << 20 and not ctx.args.skip_zip_hash:
                print('  checking SHA-256 of the factory zip (about 1 GB) ...')
                if sha_of(path) != BULLHEAD_ZIP_SHA256:
                    ctx.note('the factory zip is not bullhead-opm3.171019.014 (hash differs); extraction goes on, '
                             'but files will probably fail the hash check')
            inner = os.path.join(work, 'image.zip')
            if not os.path.isfile(inner):
                print('  unpacking the inner image zip ...')
                with zf.open(nested[0]) as s, open(inner, 'wb') as d:
                    shutil.copyfileobj(s, d, 1 << 20)
        else:
            inner = path
    else:
        ctx.note('--bullhead must be the factory .zip, the inner image-*.zip, or a folder with vendor.img/system.img')
        return
    if inner:
        with zipfile.ZipFile(inner) as zf:
            for n in need:
                if n in imgs:
                    continue
                if n not in zf.namelist():
                    ctx.note('%s not found inside %s' % (n, os.path.basename(inner)))
                    continue
                dst = os.path.join(work, n)
                if not os.path.isfile(dst) or os.path.getsize(dst) != zf.getinfo(n).file_size:
                    print('  unpacking %s ...' % n)
                    with zf.open(n) as s, open(dst, 'wb') as d:
                        shutil.copyfileobj(s, d, 1 << 20)
                imgs[n] = dst
    for n, items in sorted(need.items()):
        if n not in imgs:
            continue
        listfile = os.path.join(work, n + '.list')
        dest = os.path.join(work, n + '.out')
        shutil.rmtree(dest, ignore_errors=True)
        with open(listfile, 'w') as f:
            f.write('\n'.join(p.lstrip('/') for _r, p in items) + '\n')
        print('  reading %d files from %s with 7z ...' % (len(items), n))
        subprocess.run([z, 'x', '-y', '-spd', '-bso0', '-bsp0', '-bse0', '-o' + dest, imgs[n], '-i@' + listfile],
                       stdin=subprocess.DEVNULL, check=False)
        for r, p in items:
            f = os.path.join(dest, p.lstrip('/'))
            if not os.path.isfile(f):
                continue
            data = open(f, 'rb').read()
            if r is None:                      # IMS apk: kept as input for ims/port_ims_apk.py
                if hashlib.sha256(data).hexdigest() == IMS_INPUT_SHA256:
                    os.makedirs(os.path.dirname(IMS_INPUT), exist_ok=True)
                    open(IMS_INPUT, 'wb').write(data)
                else:
                    ctx.note('ims.apk in this factory image is not the pinned one; not saved')
                continue
            if r.group == 'bullhead-patched':
                data = apply_patch(data, r.source.split('+patch:')[1])
                if data is None:
                    ctx.note('patch for %s does not fit this file' % r.path)
                    continue
            ctx.install(r, data=data)
    if not ctx.args.keep_work:
        shutil.rmtree(work, ignore_errors=True)


def apply_patch(data, name):
    with open(os.path.join(HERE, 'patches', name + '.json')) as f:
        p = json.load(f)
    if hashlib.sha256(data).hexdigest() != p['base_sha256']:
        return None
    b = bytearray(data)
    for off, old, new in p['edits']:
        o, n = bytes.fromhex(old), bytes.fromhex(new)
        if bytes(b[off:off + len(o)]) != o:
            return None
        b[off:off + len(n)] = n
    return bytes(b)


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
    script = {'getparm': os.path.join(DEVICE, 'camera', 'compat', 'patch_getparm_dispatch.py')}[name]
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


# ----------------------------------------------------------------- community


def stage_community(ctx, root):
    rows = ctx.todo('community')
    if not rows:
        print('[community] nothing to do')
        return
    root = os.path.abspath(root)
    print('[community] %d files to copy from %s' % (len(rows), os.path.basename(root)))
    for r in rows:
        f = first_existing(root, [r.source, r.source[len('proprietary/'):]])
        if f:
            ctx.install(r, src_path=f)


# ------------------------------------------------------------------ bundled


def stage_bundled(ctx):
    """Files shipped in extract/bundled/ (no other known source)."""
    rows = ctx.todo('unknown')
    if not rows:
        print('[bundled] nothing to do')
        return
    root = os.path.join(HERE, 'bundled')
    for r in rows:
        f = os.path.join(root, r.path)
        if os.path.isfile(f):
            ctx.install(r, src_path=f)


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


def stage_lumia(ctx, paths, fwrepo):
    rows = ctx.todo('lumia', 'lumia-appx')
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
    if fwrepo:
        ws.add_dir(os.path.abspath(fwrepo))
    print('[lumia] %d candidate files indexed' % len(ws))
    ois = None
    for r in rows:
        k = r.source.split(':')
        data = None
        if k[0] == 'modem':
            f = ws.find(os.path.basename(k[1]), r.sha)
            data = open(f, 'rb').read() if f else None
        elif k[1] == 'copy':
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
                             'python3 -m pip install --target extract/.pylib unicorn   (then run again)' % r.path)
                except (ValueError, RuntimeError, struct.error, IndexError) as e:
                    ctx.note('%s: %s' % (r.path, e))
        elif k[1] == 'cdata':
            # win:cdata:<file> - a Windows file written as the C source the ROM is built from
            f = ws.find(k[2])
            if f:
                try:
                    data = winfw.pn547_c_array(open(f, 'rb').read())
                except ValueError as e:
                    ctx.note('%s: %s' % (k[2], e))
        elif k[1] == 'split':
            f = ws.find(k[2])
            if f:
                try:
                    data = winfw.split_mbn(open(f, 'rb').read(), k[3])
                except ValueError as e:
                    ctx.note('%s: %s' % (k[2], e))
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
    """camera/windows_color/windows-{rear,front}-color.lcm: colour tables computed from your phone's files.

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
            ctx.note('lcm: %s needs windows-iq-mapped.bin and windows-%s.dcc first (give --lumia, see docs/EXTRACT.md)'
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
                 'python3 -m pip install --target extract/.pylib unicorn   (then run again)')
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


# ---------------------------------------------------------------------- wifi


def stage_wifi(ctx, pkg):
    rows = ctx.todo('wifi', 'generated')
    if not rows:
        print('[wifi] nothing to do')
        return
    try:
        parts = winfw.ath10k_split(open(pkg, 'rb').read())
    except (ValueError, OSError) as e:
        ctx.note('wifi package: %s' % e)
        return
    print('[wifi] splitting firmware-6.bin')
    for r in rows:
        if r.group == 'wifi':
            ctx.install(r, data=parts[os.path.basename(r.path)])
        else:
            ctx.install(r, data=winfw.wifi_provenance_json(parts))


# ---------------------------------------------------------------- vendor tree


def stage_vendor_tree(ctx):
    """Makefiles of vendor/msft/talkman/ (no blobs), shipped in extract/vendor-tree/."""
    for r in ctx.todo('vendor-tree'):
        f = os.path.join(HERE, r.source)
        if os.path.isfile(f):
            ctx.install(r, src_path=f)


# ------------------------------------------------------------------ widevine

WV_OLD = b'libprotobuf-cpp-lite.so\x00'
WV_NEW = b'libprotobuf-cpp-lv29.so\x00'


def stage_widevine(ctx):
    """Oreo libwvdrmengine.so (extracted from the bullhead image) -> the 12L copy.

    Same recipe as drm/patch_widevine.py: the one DT_NEEDED string "libprotobuf-cpp-lite.so" in
    .dynstr becomes "libprotobuf-cpp-lv29.so" (same length, nothing else moves), so the plugin
    loads its own protobuf-lite 3.0 copy (drm/prebuilt/vendor/lib*/libprotobuf-cpp-lv29.so).
    The input must be the pristine bullhead file (hash from the manifest) and the result has to
    match the manifest hash, otherwise nothing is installed.
    """
    rows = ctx.todo('widevine-patched')
    if not rows:
        print('[widevine] nothing to do')
        return
    by_path = {r.path: r for r in ctx.rows}
    for r in rows:
        base_path = r.source.split('+')[0].split(':', 1)[1]          # vendor/lib/mediadrm/libwvdrmengine.so
        base = by_path.get(base_path)
        if base is None or status_of(base, ctx.out) != 'ok':
            ctx.note('widevine: %s must be extracted first (--bullhead)' % base_path)
            continue
        with open(base.target(ctx.out), 'rb') as f:
            data = f.read()
        if data.count(WV_OLD) != 1:
            ctx.note('widevine: %s does not contain the expected string exactly once' % base_path)
            continue
        i = data.find(WV_OLD)
        ctx.install(r, data=data[:i] + WV_NEW + data[i + len(WV_OLD):])


# -------------------------------------------------------------- device / ims


def stage_device(ctx):
    for r in ctx.todo('device'):
        f = os.path.join(DEVICE, r.source)
        if os.path.isfile(f):
            ctx.install(r, src_path=f)


def stage_ims(ctx):
    video = [r for r in ctx.rows if r.group == 'ims-derived' and r.source == 'ims-port:video']
    if all(status_of(r, ctx.out) == 'ok' for r in video):
        return
    script = os.path.join(DEVICE, 'ims', 'patch_video_blobs.py')
    if not os.path.isfile(script):
        return
    print('[ims] patching the IMS video libraries (ims/patch_video_blobs.py)')
    res = subprocess.run([sys.executable, '-I', script], capture_output=True, text=True)
    if res.returncode != 0:
        ctx.note('patch_video_blobs.py failed (are the bullhead libs extracted first?): %s'
                 % (res.stderr.strip().splitlines() or ['?'])[-1][:120])


# ------------------------------------------------------------------- report


def report(ctx, rows, producing):
    out = ctx.out
    by = {}
    for r in rows:
        by.setdefault(r.group, []).append((r, status_of(r, out)))
    lines, bad_required, bad_manual = [], 0, 0
    lines.append('%-17s %6s %6s %6s   %s' % ('group', 'OK', 'WRONG', 'MISSING', 'source to supply'))
    for g in sorted(by):
        items = by[g]
        n_ok = sum(1 for _r, s in items if s == 'ok')
        n_w = sum(1 for _r, s in items if s == 'wrong')
        n_m = sum(1 for _r, s in items if s == 'missing')
        hint, producible = GROUPS.get(g, ('?', True))
        lines.append('%-17s %6d %6d %6d   %s' % (g, n_ok, n_w, n_m, '' if n_w + n_m == 0 else hint))
        if g != 'stale':
            if producible:
                bad_required += n_w + n_m
            else:
                bad_manual += n_w + n_m
    lines.append('')
    detail = []
    for g in sorted(by):
        for r, s in by[g]:
            if s == 'ok' or g == 'stale':
                continue
            if r.path in ctx.refused:
                detail.insert(0, '[REFUSED] %-15s %s (your source file has hash %s..., expected %s...; '
                                 'wrong version of the source, NOT installed)' % (g, r.path, ctx.refused[r.path][:12], r.sha[:12]))
                continue
            tag = 'WRONG  ' if s == 'wrong' else 'MISSING'
            extra = ' (file on disk has another hash; expected %s...)' % r.sha[:12] if s == 'wrong' else ''
            detail.append('[%s] %-15s %s%s' % (tag, g, r.path, extra))
    total = len([r for r in rows if r.group != 'stale'])
    ok = sum(1 for g in by if g != 'stale' for _r, s in by[g] if s == 'ok')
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
    if bad_required == 0 and bad_manual == 0:
        print('All files OK. You can build the ROM.')
        return 0
    if bad_required == 0:
        print('Everything this script can produce is OK.')
        print('%d file(s) still need work that is not automated (marked unknown).' % bad_manual)
        print('See extract/sources.md "Known gaps".')
        return 3
    need = sorted({GROUPS.get(r.group, ('?',))[0] for r in rows if r.group in GROUPS and GROUPS[r.group][1]
                   and status_of(r, out) != 'ok'})
    print('Not finished. Run again with the missing source(s):')
    for n in need:
        print('   ' + n)
    return 2


# ---------------------------------------------------------------------- main


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--bullhead', metavar='ZIP', help='Nexus 5X factory image zip (bullhead-opm3.171019.014)')
    ap.add_argument('--clark', metavar='DIR', help='checkout of TheMuppets/proprietary_vendor_motorola (lineage-17.1, e7d7ee73)')
    ap.add_argument('--lumia', metavar='PATH', action='append', default=[],
                    help='folder with files copied from your Lumia 950, or an NTFS/FAT image (can be repeated)')
    ap.add_argument('--community', metavar='DIR', help='checkout of Android4Lumia950/android_vendor_msft_talkman (lineage-18.1-julian)')
    ap.add_argument('--fwrepo', metavar='DIR', help='checkout of Android4Lumia950/firmware-microsoft-talkman (optional extra place to look)')
    ap.add_argument('--wifi', metavar='FILE', help='linux-firmware ath10k/QCA6174/hw3.0/firmware-6.bin (pinned revision; '
                    'default: wifi/firmware-reference/firmware-6.bin of this device tree)')
    ap.add_argument('--device-dir', metavar='DIR', help='device/msft/talkman folder that receives the @device/ files '
                    '(default: the folder this script belongs to)')
    ap.add_argument('--out', default=DEFAULT_OUT, help='destination (default: vendor/msft/talkman/proprietary)')
    ap.add_argument('--manifest', default=os.path.join(HERE, 'sha256-manifest.txt'))
    ap.add_argument('--verify-only', action='store_true', help='do not extract, only check the files in --out')
    ap.add_argument('--allow-mismatch', action='store_true', help='install files even if the hash differs (unsafe)')
    ap.add_argument('--work', default=os.path.join(HERE, '.work'), help='scratch folder (needs about 4 GB for --bullhead)')
    ap.add_argument('--keep-work', action='store_true')
    ap.add_argument('--skip-zip-hash', action='store_true')
    ap.add_argument('--report', default=os.path.join(HERE, 'last-report.txt'))
    args = ap.parse_args(argv)

    if args.device_dir:
        DEVICE_DIR[0] = os.path.abspath(args.device_dir)
    rows = load_manifest(args.manifest)
    ctx = Ctx(args, rows)
    print('Target folder: %s' % ctx.out)
    if not args.verify_only:
        if not (args.bullhead or args.clark or args.lumia or args.community or args.wifi or args.fwrepo):
            print('No source given. Use --verify-only to only check, or see --help.')
        os.makedirs(ctx.out, exist_ok=True)
        os.makedirs(args.work, exist_ok=True)
        try:
            if args.bullhead:
                stage_bullhead(ctx, args.bullhead)
            if args.clark:
                stage_clark(ctx, args.clark)
                stage_camera_modified(ctx, args.clark)
            if args.community:
                stage_community(ctx, args.community)
            if args.lumia or args.fwrepo:
                stage_lumia(ctx, args.lumia, args.fwrepo)
            wifi_pkg = args.wifi
            default_pkg = os.path.join(DEVICE_DIR[0], 'wifi', 'firmware-reference', 'firmware-6.bin')
            if not wifi_pkg and os.path.isfile(default_pkg):
                wifi_pkg = default_pkg
            if wifi_pkg:
                stage_wifi(ctx, wifi_pkg)
            stage_lcm(ctx)
            stage_bundled(ctx)
            stage_vendor_tree(ctx)
            stage_widevine(ctx)
            stage_device(ctx)
            stage_ims(ctx)
        finally:
            if not args.keep_work:
                shutil.rmtree(args.work, ignore_errors=True)
    return report(ctx, rows, not args.verify_only)


if __name__ == '__main__':
    sys.exit(main())
