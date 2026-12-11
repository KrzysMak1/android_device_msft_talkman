"""Helpers that read files from a Lumia 950 Windows 10 Mobile dump.

Pure Python 3 standard library. No network. Run with `python3 -I`.

What lives here:
  * WindowsSource  - finds files by name in a folder (or in an NTFS/FAT image via 7z)
  * split_mbn      - cut a Qualcomm ELF .mbn into the .mdt / .bNN pieces Android loads
  * extract_ois    - cut the OIS .kar firmware out of a camera DCC file
  * pe_map         - memory-map a Windows PE file (.sys/.dll) the way the camera code expects
  * ath10k_split   - split the public linux-firmware ath10k package into qwlan30.bin / otp30.bin
  * pn547_c_array  - write the NXP PN547 firmware (nxppn547fw.dat) as the C source the NFC library is built from
"""
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess

# ---------------------------------------------------------------- file lookup

WOF_SUFFIX = ':WofCompressedData'


class WindowsSource:
    """Index of candidate files by lower-case file name."""

    def __init__(self, cache=None):
        self.by_name = {}
        self.cache = cache  # where WOF-decompressed copies go (default: next to the file)

    def add_dir(self, root):
        for base, _dirs, files in os.walk(root):
            names = set(files)
            for f in files:
                if f.endswith(WOF_SUFFIX):
                    continue
                path = os.path.join(base, f)
                if f + WOF_SUFFIX in names:
                    path = self._unwof(path)
                if path:
                    self.by_name.setdefault(f.lower(), []).append(path)

    def _unwof(self, path):
        """Windows "system compressed" file: 7-Zip leaves the real data in a
        side stream. Decompress it once and index the result instead."""
        import wof
        try:
            data = wof.decompress_file(path)
        except ValueError:
            return None
        out_dir = self.cache or os.path.dirname(path)
        os.makedirs(out_dir, exist_ok=True)
        out = os.path.join(out_dir, os.path.basename(path) + '.unwof')
        if not os.path.exists(out):
            with open(out, 'wb') as f:
                f.write(data)
        return out

    def find(self, name, want_sha=None):
        """Return a path for `name`. If want_sha is given, prefer a candidate with that hash."""
        cands = self.by_name.get(name.lower(), [])
        if want_sha:
            for c in cands:
                if sha256_file(c) == want_sha:
                    return c
        return cands[0] if cands else None

    def find_glob(self, regex):
        rx = re.compile(regex, re.I)
        out = []
        for name, paths in self.by_name.items():
            if rx.fullmatch(name):
                out.extend(paths)
        return sorted(out)

    def __len__(self):
        return sum(len(v) for v in self.by_name.values())


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def sevenzip():
    for n in ('7zz', '7z', '7za'):
        p = shutil.which(n)
        if p:
            return p
    return None


def unpack_with_7z(image, dest, patterns):
    """Extract files whose NAME matches any pattern (recursive) from an NTFS/FAT/ext image.

    7z returns an error code for truncated images although the files are fine, so the
    return code is ignored. The caller checks hashes afterwards.
    """
    z = sevenzip()
    if not z:
        raise RuntimeError('7z is needed to read disk images (install p7zip / 7zip)')
    os.makedirs(dest, exist_ok=True)
    cmd = [z, 'x', '-y', '-bso0', '-bsp0', '-bse0', '-o' + dest, image, '-r'] + ['-ir!' + p for p in patterns]
    subprocess.run(cmd, stdin=subprocess.DEVNULL, check=False)


# -------------------------------------------------------------------- .mbn


def split_mbn(data, ext):
    """Return the bytes of `<name>.<ext>` for a Qualcomm 32-bit ELF .mbn.

    ext: 'mdt' (ELF header + program headers + hash segment) or 'bNN' (segment NN; b00 is the
    ELF header + program headers). Returns None when the segment does not exist or is empty.
    """
    if data[:4] != b'\x7fELF' or data[4] != 1:
        raise ValueError('not a 32-bit ELF file')
    e_phoff, = struct.unpack_from('<I', data, 28)
    phentsize, phnum = struct.unpack_from('<HH', data, 42)
    hdr_end = e_phoff + phentsize * phnum
    segs = [struct.unpack_from('<8I', data, e_phoff + i * phentsize) for i in range(phnum)]

    def seg(i):
        return data[segs[i][1]:segs[i][1] + segs[i][4]]

    if ext == 'mdt':
        return data[:hdr_end] + (seg(1) if phnum > 1 else b'')
    m = re.fullmatch(r'b(\d\d)', ext)
    if not m:
        raise ValueError('bad extension ' + ext)
    n = int(m.group(1))
    if n == 0:
        return data[:hdr_end]
    if n >= phnum or segs[n][4] == 0:
        return None
    return seg(n)


# -------------------------------------------------------------------- OIS


def _sha(b):
    return hashlib.sha256(b).hexdigest()


def extract_ois_from_dcc(data):
    """Return (name, raw .kar bytes) from one DCC file, or None if it has no OIS block.

    Same checks as the project's original extractor: DCC v31, block id 17 holds a DTI
    element whose comment names the .kar file.
    """
    if len(data) < 60 or struct.unpack_from('>I', data, 0)[0] != 31:
        return None
    if struct.unpack_from('>I', data, 4)[0] != len(data):
        return None
    count = struct.unpack_from('<I', data, 52)[0]
    if not 0 < count < 256:
        return None
    off = 56 + 6 * count
    blocks = []
    for i in range(count):
        kind, size = struct.unpack_from('>HI', data, 56 + 6 * i)
        if size <= 0 or off + size > len(data) - 4:
            return None
        if kind == 17:
            blocks.append(data[off:off + size])
        off += size
    if off != len(data) - 4 or len(blocks) != 1:
        return None
    block = blocks[0]
    if block[0] != 0 or block[3] != 2 or int.from_bytes(block[1:3], 'little') != len(block):
        return None
    csize = int.from_bytes(block[5:7], 'little')
    comment = block[8:4 + csize]
    if csize < 5 or not comment.endswith(b'\0'):
        return None
    m = re.search(r'(bu242(?:10|14)_[A-Za-z0-9_.-]+\.kar)', comment[:-1].decode('ascii', 'replace'))
    if not m:
        return None
    raw = block[4 + csize:]
    if len(raw) < 86 or raw[0] != 2 or raw[3] != 0:
        return None
    total = int.from_bytes(raw[1:3], 'little')
    fwsize = int.from_bytes(raw[20:22], 'little')
    if total != len(raw) or total != fwsize + 22 or fwsize % 64:
        return None
    return m.group(1), raw


# ---------------------------------------------------------------- PE mapping


def pe_map(data, variant):
    """Memory-map a PE file: headers + every section at its virtual address.

    variant 'full'  : padded with zeros up to SizeOfImage
    variant 'trim'  : ends where the last section's raw data ends
    """
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        raise ValueError('not a PE file')
    nsec, = struct.unpack_from('<H', data, pe + 6)
    opt_size, = struct.unpack_from('<H', data, pe + 20)
    opt = pe + 24
    size_of_image, = struct.unpack_from('<I', data, opt + 56)
    size_of_headers, = struct.unpack_from('<I', data, opt + 60)
    out = bytearray(size_of_image)
    out[:size_of_headers] = data[:size_of_headers]
    end = size_of_headers
    sec = opt + opt_size
    for i in range(nsec):
        _name, _vsize, va, rsize, roff = struct.unpack_from('<8sIIII', data, sec + 40 * i)
        chunk = data[roff:roff + rsize] if rsize else b''
        out[va:va + len(chunk)] = chunk
        end = max(end, va + len(chunk))
    return bytes(out) if variant == 'full' else bytes(out[:end])


def _thumb_imm16(hw1, hw2):
    return ((hw1 & 0xf) << 12) | (((hw1 >> 10) & 1) << 11) | (((hw2 >> 12) & 7) << 8) | (hw2 & 0xff)


def _thumb_set_imm16(hw1, hw2, v):
    hw1 = (hw1 & ~0x040f) | ((v >> 12) & 0xf) | (((v >> 11) & 1) << 10)
    hw2 = (hw2 & ~0x70ff) | (((v >> 8) & 7) << 12) | (v & 0xff)
    return hw1, hw2


def pe_rebase(image, new_base):
    """Apply base relocations to a mapped PE image (as the Windows loader does
    when it loads the DLL at `new_base`). The PE header itself is not changed.

    Supports IMAGE_REL_BASED_HIGHLOW (3) and IMAGE_REL_BASED_THUMB_MOV32 (7,
    a Thumb-2 MOVW/MOVT pair), which is all an ARM32 Windows DLL uses."""
    img = bytearray(image)
    pe = struct.unpack_from('<I', img, 0x3c)[0]
    opt = pe + 24
    old_base, = struct.unpack_from('<I', img, opt + 28)
    delta = (new_base - old_base) & 0xffffffff
    rva, size = struct.unpack_from('<II', img, opt + 96 + 5 * 8)
    p, end = rva, rva + size
    while p + 8 <= end:
        page, block = struct.unpack_from('<II', img, p)
        if block < 8:
            break
        for j in range((block - 8) // 2):
            entry, = struct.unpack_from('<H', img, p + 8 + 2 * j)
            kind, at = entry >> 12, page + (entry & 0xfff)
            if kind == 0:
                continue
            if kind == 3:
                v, = struct.unpack_from('<I', img, at)
                struct.pack_into('<I', img, at, (v + delta) & 0xffffffff)
            elif kind == 7:
                w1, w2, t1, t2 = struct.unpack_from('<HHHH', img, at)
                v = _thumb_imm16(w1, w2) | (_thumb_imm16(t1, t2) << 16)
                v = (v + delta) & 0xffffffff
                w1, w2 = _thumb_set_imm16(w1, w2, v & 0xffff)
                t1, t2 = _thumb_set_imm16(t1, t2, v >> 16)
                struct.pack_into('<HHHH', img, at, w1, w2, t1, t2)
            else:
                raise ValueError('unsupported relocation type %d' % kind)
        p += block
    return bytes(img)


# Load addresses the camera tools expect for the mapped Windows images.
# msvcr120.dll is mapped as if Windows loaded it at 0x40000000.
PE_REBASE = {'msvcr120.dll': 0x40000000}


# --------------------------------------------------------------------- NFC


def pn547_c_array(dat):
    """C source of libpn547_fw.so (nfc/src/libpn547_fw.c) for the NXP PN547 download image
    `nxppn547fw.dat` (Windows\\System32\\nxppn547fw.dat). The text is exactly what the maintainers built from."""
    if len(dat) != 34590:
        raise ValueError('nxppn547fw.dat has an unexpected size (%d)' % len(dat))
    rows = ['0x%02x' % b for b in dat]
    lines = [', '.join(rows[i:i + 16]) for i in range(0, len(rows), 16)]
    body = ',\n'.join(lines)
    size = '0x%02x, 0x%02x' % (len(dat) & 255, len(dat) >> 8)
    return ('/* Talkman PN547 download image from WOA nxppn547fw.dat (FirmwareMap 5 and 8). */\n'
            'const unsigned char gphDnldNfc_DlSequence[] = {\n' + body + '\n};\n\n'
            'const unsigned char* gphDnldNfc_DlSeq = gphDnldNfc_DlSequence;\n\n'
            'const unsigned char gphDnldNfc_DlSeqSz[] = {\n    ' + size + '\n};\n').encode('ascii')


# ------------------------------------------------------------------- Wi-Fi

ATH10K_SHA256 = '04d3bad5efa3f9fbe3ba53fd3e25fa9b0585ed227eea8111303b4e08861f979d'
ATH10K_SOURCE = 'https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/ath10k/QCA6174/hw3.0/firmware-6.bin'


def ath10k_split(package_bytes):
    """Return {'qwlan30.bin': ..., 'otp30.bin': ...} from linux-firmware ath10k firmware-6.bin."""
    if _sha(package_bytes) != ATH10K_SHA256:
        raise ValueError('wrong firmware-6.bin revision (sha256 %s)' % _sha(package_bytes))
    if not package_bytes.startswith(b'QCA-ATH10K\0'):
        raise ValueError('bad ath10k magic')
    offset, fields = 12, {}
    while offset + 8 <= len(package_bytes):
        key, size = struct.unpack_from('<II', package_bytes, offset)
        offset += 8
        if key in fields or size > len(package_bytes) - offset:
            raise ValueError('bad ath10k container')
        fields[key] = package_bytes[offset:offset + size]
        offset += (size + 3) & ~3
    return {'qwlan30.bin': fields[3], 'otp30.bin': fields[4]}


def wifi_provenance_json(parts):
    records = [{'file': n, 'size': len(parts[n]), 'sha256': _sha(parts[n])} for n in ('qwlan30.bin', 'otp30.bin')]
    doc = {'source': ATH10K_SOURCE, 'package_sha256': ATH10K_SHA256, 'version': 'WLAN.RM.4.4.1-00309-',
           'wmi_op_version': 4, 'htt_op_version': 3, 'board_data_modified': False, 'files': records}
    return (json.dumps(doc, indent=2) + '\n').encode()
