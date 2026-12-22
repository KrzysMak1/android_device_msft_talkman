"""Rebuild camera/windows_color/windows-{rear,front}-color.lcm from your own Lumia files.

The two .lcm files are a table of 481 x 481 colour matrices. Every matrix is computed by the
original Microsoft code of qccamcore8992.sys from the camera tuning file (.dcc) of the phone.
This module runs that original code on the PC in the Unicorn CPU emulator (Python package
"unicorn", the only extra dependency of the whole extract flow) and packs the result.

Inputs  : windows-iq-mapped.bin (the memory image of qccamcore8992.sys, made by extract_all.py),
          windows-rear.dcc (0AEACA05.dcc) or windows-front.dcc (0A214000.dcc).
Output  : the .lcm file, byte for byte what the maintainers built on the phone.

Nothing from Windows is stored in this repository. About 3 minutes per table.
"""
import hashlib
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# `pip install --target extract/.pylib unicorn` (the scripts run with python3 -I, which skips user site-packages)
sys.path.insert(0, os.path.join(HERE, '.pylib'))

GRID = 481
LO, HI = 32, 512          # integer R/G and B/G response range, inclusive


def fnv(data):
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xffffffff
    return h


def _fnv_fast(data):
    # same value as fnv(), about 4x quicker for the 8 MB table
    h = 2166136261
    for b in memoryview(data):
        h = ((h ^ b) * 16777619) & 0xffffffff
    return h


class Emu:
    """Original stock code in Unicorn. Only bounded pool/string imports exist, anything else aborts."""

    STOP, STACK, STUB, HEAP = 0x30000000, 0x20000000, 0x38000000, 0x10000000

    def __init__(self, image):
        import unicorn
        from unicorn import arm_const as A
        self.uc, self.A = unicorn, A
        if image[:2] != b'MZ':
            raise ValueError('windows-iq-mapped.bin is not a PE memory image')
        pe = struct.unpack_from('<I', image, 0x3c)[0]
        if image[pe:pe + 4] != b'PE\0\0' or struct.unpack_from('<H', image, pe + 4)[0] != 0x1c4:
            raise ValueError('not an ARM Thumb PE image')
        opt = pe + 24
        self.base = struct.unpack_from('<I', image, opt + 28)[0]
        imp_rva = struct.unpack_from('<I', image, opt + 96 + 8)[0]
        u = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_THUMB)
        u.ctl_set_cpu_model(A.UC_CPU_ARM_CORTEX_A15)
        u.mem_map(self.base, (len(image) + 4095) & ~4095)
        u.mem_write(self.base, image)
        self.heap, self.limit = self.HEAP, 0x14000000
        u.mem_map(self.heap, self.limit - self.heap)
        u.mem_map(self.STACK, 0x100000)
        u.mem_map(self.STOP, 4096)
        u.mem_map(self.STUB, 0x10000)
        self.u = u
        self.imports = {}
        d = imp_rva
        while True:
            oft, _t, _f, name, ft = struct.unpack_from('<IIIII', image, d)
            if not name:
                break
            i = 0
            while True:
                thunk = struct.unpack_from('<I', image, oft + 4 * i)[0]
                if not thunk:
                    break
                if thunk & 0x80000000:
                    nm = 'ord%d' % (thunk & 0xffff)
                else:
                    end = image.index(b'\0', thunk + 2)
                    nm = image[thunk + 2:end].decode()
                addr = self.STUB + len(self.imports) * 16
                self.imports[addr] = nm
                u.mem_write(addr, b'\x70\x47')                      # bx lr
                u.mem_write(self.base + ft + 4 * i, struct.pack('<I', addr | 1))
                i += 1
            d += 20
        u.hook_add(unicorn.UC_HOOK_CODE, self._import, begin=self.STUB, end=self.STUB + 0xffff)
        u.hook_add(unicorn.UC_HOOK_MEM_INVALID, self._invalid)
        u.reg_write(A.UC_ARM_REG_C1_C0_2, 0xf00000)                  # VFP/NEON on
        u.reg_write(A.UC_ARM_REG_FPEXC, 0x40000000)

    # ---- helpers
    def alloc(self, n):
        if not 0 < n < 0x2000000:
            raise RuntimeError('unreasonable emulated allocation %d' % n)
        p = self.heap
        self.heap = (p + n + 15) & ~15
        if self.heap >= self.limit:
            raise RuntimeError('emulated heap budget exceeded')
        return p

    def w32(self, p, v):
        self.u.mem_write(p, struct.pack('<I', v & 0xffffffff))

    def r32(self, p):
        return struct.unpack('<I', self.u.mem_read(p, 4))[0]

    def string(self, p, maxlen=65536):
        out = bytearray()
        for i in range(maxlen):
            b = self.u.mem_read(p + i, 1)[0]
            if b == 0:
                return bytes(out)
            out.append(b)
        raise RuntimeError('unterminated string')

    def _invalid(self, _u, access, address, size, _value, _x):
        raise RuntimeError('unmapped access %d at %x (size %d)' % (access, address, size))

    def _import(self, u, address, _size, _x):
        import re
        A = self.A
        name = self.imports[address]
        r = [u.reg_read(x) for x in (A.UC_ARM_REG_R0, A.UC_ARM_REG_R1, A.UC_ARM_REG_R2, A.UC_ARM_REG_R3)]
        if name == 'ExAllocatePoolWithTag':
            value = self.alloc(r[1])
        elif name in ('ExFreePool', 'ExFreePoolWithTag', 'DbgPrintEx', 'vDbgPrintEx',
                      'vDbgPrintExWithPrefix', 'EtwWrite', 'EtwRegister'):
            value = 0
        elif name == 'memcpy_s':
            if r[3] > r[1] or r[3] > 0x2000000:
                raise RuntimeError('invalid memcpy_s')
            if r[3]:
                u.mem_write(r[0], bytes(u.mem_read(r[2], r[3])))
            value = 0
        elif name in ('strlen', 'strnlen'):
            value = len(self.string(r[0], r[1] if name == 'strnlen' else 65536))
        elif name in ('strcmp', 'strncmp'):
            a, b = self.string(r[0]), self.string(r[1])
            n = r[2] if name == 'strncmp' else max(len(a), len(b)) + 1
            a, b = a[:n], b[:n]
            value = (a > b) - (a < b)
        elif name in ('vsprintf_s', '_vsnprintf'):
            fmt = self.string(r[2]).decode('ascii')
            arg, pieces, last = r[3], [], 0
            for m in re.finditer(r'%(%|(?:0?[0-9]*)(?:[diuxXs]))', fmt):
                pieces.append(fmt[last:m.start()])
                spec = m[1]
                if spec == '%':
                    pieces.append('%')
                else:
                    v = self.r32(arg)
                    arg += 4
                    c, width = spec[-1], int(spec[:-1] or 0)
                    if c == 's':
                        text = self.string(v).decode('ascii')
                    elif c in 'di':
                        text = str(v if v < 0x80000000 else v - 0x100000000)
                    elif c == 'u':
                        text = str(v)
                    else:
                        text = format(v, 'x' if c == 'x' else 'X')
                    pieces.append(text.rjust(width, '0' if spec.startswith('0') else ' '))
                last = m.end()
            pieces.append(fmt[last:])
            data = ''.join(pieces).encode('ascii')
            if '%' in data.decode() or len(data) >= r[1]:
                raise RuntimeError('printf format not supported')
            u.mem_write(r[0], data + b'\0')
            value = len(data)
        elif name == 'isxdigit':
            value = int(chr(r[0] & 255) in '0123456789abcdefABCDEF')
        elif name in ('strcpy_s', 'strncpy_s', 'strncpy'):
            dst = r[0]
            src = r[2] if name.endswith('_s') else r[1]
            data = self.string(src)
            cap = r[1] if name.endswith('_s') else r[2]
            if name == 'strncpy_s':
                data = data[:r[3]]
            if name == 'strncpy':
                data = data[:cap].ljust(cap, b'\0')
            else:
                if len(data) >= cap:
                    raise RuntimeError('string capacity overflow')
                data += b'\0'
            u.mem_write(dst, data)
            value = 0 if name.endswith('_s') else dst
        else:
            raise RuntimeError('unsupported import %s' % name)
        u.reg_write(A.UC_ARM_REG_R0, value & 0xffffffff)

    def call(self, address, *args, budget=10000000):
        A, u = self.A, self.u
        u.reg_write(A.UC_ARM_REG_SP, self.STACK + 0xff000)
        u.reg_write(A.UC_ARM_REG_LR, self.STOP | 1)
        for reg, v in zip((A.UC_ARM_REG_R0, A.UC_ARM_REG_R1, A.UC_ARM_REG_R2, A.UC_ARM_REG_R3), args[:4]):
            u.reg_write(reg, v)
        for i, v in enumerate(args[4:]):
            self.w32(self.STACK + 0xff000 + i * 4, v)
        u.emu_start(address | 1, self.STOP, count=budget)
        if u.reg_read(A.UC_ARM_REG_PC) != self.STOP:
            raise RuntimeError('instruction budget exhausted')
        return u.reg_read(A.UC_ARM_REG_R0)


def raw_table(image, dcc, progress=None):
    """The unpacked table: 64-byte header + 481*481 matrices of 9 int32. Also returns (dcc_fnv, image_fnv)."""
    e = Emu(image)
    u = e.u
    wrapper = e.call(0x456c88)
    parser = e.r32(wrapper + 4)
    buf = e.alloc(len(dcc))
    u.mem_write(buf, dcc)
    if e.call(0x49b348, parser, buf, len(dcc), 0, budget=80000000) != 0:
        raise RuntimeError('the original parser refused this .dcc file')
    out = e.alloc(4)

    def block(i):
        if e.call(0x446b4c, e.r32(parser + 0x10), i, out):
            raise RuntimeError('tuning block %#x missing' % i)
        return e.r32(out)
    iq, af = block(6), block(0x21)
    conv = e.call(0x482848, iq, af, 0, 0, 0, budget=30000000)
    ccm = e.call(0x48f844, conv + 4, 0, 0)
    if not conv or not ccm:
        raise RuntimeError('original conversion failed')
    cfg = e.alloc(64)
    u.mem_write(cfg, bytes(64))
    u.mem_write(cfg + 12, struct.pack('<HH', 1, 1))
    awb = e.call(0x497048, conv + 0x9c, conv + 0x2f4, conv + 0x30c, conv + 0x4f8, conv + 0x500, cfg)
    if not awb:
        raise RuntimeError('original AWB constructor failed')
    lut, curves = e.r32(awb + 0x2e0), awb + 0x3a4
    if u.mem_read(curves, 1)[0] != 28:
        raise RuntimeError('unexpected curve count')
    default_wb = bytes(u.mem_read(awb + 0x1c, 128))
    point, info, temp = e.alloc(4), e.alloc(20), e.alloc(4)
    wbp, ae, mode = e.alloc(128), e.alloc(32), e.alloc(32)
    u.mem_write(ae, bytes(32))
    u.mem_write(mode, bytes(32))
    pk = struct.Struct('<hh').pack
    info_init = struct.pack('<5I', 0xffff, 0, 0, 0, 0)
    rows = [bytes(64)]
    dcc_fnv, img_fnv = fnv(dcc), fnv(image)
    chunks = []
    for red in range(LO, HI + 1):
        for blue in range(LO, HI + 1):
            u.mem_write(point, pk(red, blue))
            u.mem_write(info, info_init)
            e.call(0x4a785c, point, info, curves)
            pr, pb = struct.unpack('<hh', u.mem_read(point, 4))     # the call may adjust the point
            w0 = e.r32(info)
            i, j = struct.unpack('<bb', struct.pack('<H', w0 & 0xffff))
            if not (0 <= i < 28 and 0 <= j < 28):
                raise RuntimeError('curve index out of range at %d,%d' % (red, blue))
            u.mem_write(temp, b'\xff\xff\xff\xff')
            if e.call(0x4a8048, lut, 28, 256, pr, 256, pb, 0xffffffff, 0xffffffff, temp, 0):
                raise RuntimeError('CCT lookup failed at %d,%d' % (red, blue))
            cct = struct.unpack('<h', u.mem_read(temp, 2))[0]
            wb = bytearray(default_wb)
            wb[4:24] = struct.pack('<5I', cct & 0xffffffff, pr & 0xffffffff, pb & 0xffffffff, pr & 0xffffffff, pb & 0xffffffff)
            wb[0x48:0x48 + 20] = bytes(u.mem_read(info, 20))
            u.mem_write(wbp, bytes(wb))
            e.call(0x48fef8, ccm, ae, 0, wbp, mode)
            res = e.call(0x490204, ccm)
            m = bytes(u.mem_read(res + 44, 36))
            vals = struct.unpack('<9i', m)
            for row in range(3):
                s = sum(vals[row * 3:row * 3 + 3])
                if any(abs(v) > 131072 for v in vals[row * 3:row * 3 + 3]) or not 16000 <= s <= 16800:
                    raise RuntimeError('matrix out of range at %d,%d' % (red, blue))
            chunks.append(m)
        if progress and red % 32 == 0:
            progress(red)
    body = b''.join(chunks)
    header = struct.pack('<16I', 0x314d434c, 1, 32, 512, 481, 9, 14, fnv(body), dcc_fnv, img_fnv, 0, 0, 0, 0, 0, 0)
    return header + body, dcc_fnv, img_fnv


def pack(raw, sensor):
    """Lossless row RLE of the raw table (the .lcm file format 2)."""
    h = list(struct.unpack_from('<16I', raw))
    if h[:7] != [0x314d434c, 1, 32, 512, 481, 9, 14] or fnv(raw[64:]) != h[7]:
        raise ValueError('raw table damaged')
    offsets, runs = [], []
    for r in range(GRID):
        offsets.append(len(runs))
        start = r * GRID
        last = raw[64 + start * 36:64 + (start + 1) * 36]
        for b in range(1, GRID + 1):
            matrix = raw[64 + (start + b) * 36:64 + (start + b + 1) * 36] if b < GRID else None
            if matrix != last:
                runs.append(struct.pack('<HH', b - 1, 0) + last)
                last = matrix
    offsets.append(len(runs))
    payload = struct.pack('<%dI' % (GRID + 1), *offsets) + b''.join(runs)
    header = [0x324d434c, 2, 32, 512, 481, 9, 14, h[7], h[8], h[9], len(runs), fnv(payload), sensor, 0, 0, 0]
    return struct.pack('<16I', *header) + payload


def make_lcm(image, dcc, sensor, progress=None):
    raw, _d, _i = raw_table(image, dcc, progress)
    return pack(raw, sensor)


if __name__ == '__main__':
    if len(sys.argv) != 5 or sys.argv[3] not in ('rear', 'front'):
        sys.exit('usage: lcmgen.py windows-iq-mapped.bin windows-{rear,front}.dcc rear|front out.lcm')
    img = open(sys.argv[1], 'rb').read()
    d = open(sys.argv[2], 'rb').read()
    data = make_lcm(img, d, 0 if sys.argv[3] == 'rear' else 1, lambda r: print('red', r, flush=True))
    open(sys.argv[4], 'wb').write(data)
    print(hashlib.sha256(data).hexdigest())
