"""Run the real original_aec_engine.h (built for ARM32) with the original Windows math in Unicorn.

Needs the user's own extracted Windows files (windows-iq-mapped.bin, windows-{rear,front}.dcc,
the directory named by TALKMAN_CAMERA_ETC). Nothing from them is stored here. The NVM image is
synthetic: results are NOT those of any particular phone. clang + lld build the ARM code.
"""
import math, os, pathlib, re, struct, subprocess, tempfile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_PROT_ALL
from unicorn.arm_const import *

HERE = pathlib.Path(__file__).resolve().parent
ETC = pathlib.Path(os.environ.get('TALKMAN_CAMERA_ETC', ''))
FACTORY = pathlib.Path(os.environ.get('TALKMAN_FACTORY_DIR', ''))  # windows-factory-{rear,front}.bin
WIN_BASE, BIN_BASE, STUB, HEAP, STACK, STOP = 0x400000, 0x10000000, 0x30000000, 0x40000000, 0x60000000, 0x70000000
HEAP_SIZE = 0x10000000
NM = os.environ.get('NM', 'llvm-nm-18')


def build(out, tone_axis_dir=None):
    cc = ['clang', '--target=armv7a-linux-gnueabihf', '-mthumb', '-mcpu=cortex-a15', '-mfloat-abi=softfp',
          '-mfpu=neon', '-O1', '-ffreestanding', '-fno-builtin', '-fno-pic', '-nostdlibinc',
          '-isystem', str(HERE / 'armstubs'), '-I', str(out), '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-function',
          '-Wno-unused-variable', '-Wno-int-to-pointer-cast', '-Wno-pointer-to-int-cast']
    obj, elf, stubs = out / 'driver.o', out / 'driver.elf', out / 'stubs.s'
    if tone_axis_dir:
        cc += ['-I', tone_axis_dir, '-DTEST_TONE']
    elif not (HERE.parent / 'tone_axis.h').exists():
        # Generated, unpublished table (tone shadow diagnostics only): a one-row stand-in.
        (out / 'tone_axis.h').write_text('static const struct tone_row tone_axis[] = {{256, 1}};\n')
    subprocess.run(cc + ['-c', str(HERE / 'engine_driver.c'), '-o', str(obj)], check=True)
    und = sorted({l.split()[-1] for l in subprocess.run([NM, '-u', str(obj)], capture_output=True, text=True,
                                                        check=True).stdout.splitlines() if l.strip()})
    text = '.text\n.syntax unified\n.thumb\n'
    for n in und:
        if n in ('errno', 'stderr'):
            text += f'.data\n.global {n}\n{n}: .word 0\n.text\n'
        else:
            text += f'.global {n}\n.thumb_func\n.type {n},%function\n{n}: bx lr\n nop\n'
    stubs.write_text(text)
    subprocess.run(cc[:6] + ['-c', str(stubs), '-o', str(out / 'stubs.o')], check=True)
    subprocess.run(['ld.lld', '-static', '-e', 'drv_init', f'--image-base={BIN_BASE:#x}', str(obj),
                    str(out / 'stubs.o'), '-o', str(elf)], check=True)
    return elf, und


def synthetic_nvm(front):
    """Structurally valid parsed NVM (talkman_nvm_check.h), otherwise zero."""
    b = bytearray(1932)
    struct.pack_into('<I', b, 0x9c, len(b))
    struct.pack_into('<II', b, 0x84, 0x1234, 0x1234)
    if not front:
        for base, avail in ((0x10, 0x54), (0x24, 0x56), (0x38, 0x58)):
            struct.pack_into('<10H', b, base, 200, *[100] * 9)
            struct.pack_into('<H', b, avail, 0x1ff)
    return bytes(b)


class Host:
    def __init__(self, front, props=None, workdir=None, tone_axis_dir=None):
        self.front, self.props, self.logs = front, dict(props or {}), []
        self.tmp = pathlib.Path(workdir or tempfile.mkdtemp(prefix='tkaec-'))
        elf, und = build(self.tmp, tone_axis_dir)
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
        cpacr = u.reg_read(UC_ARM_REG_CP_REG, (15, 0, 0, 1, 0, 0, 2))  # enable cp10/cp11
        u.reg_write(UC_ARM_REG_CP_REG, (15, 0, 0, 1, 0, 0, 2, cpacr | (0xf << 20)))
        u.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        for base, size in ((STUB, 0x10000), (HEAP, HEAP_SIZE), (STACK - 0x800000, 0x800000), (STOP, 0x1000)):
            u.mem_map(base, size, UC_PROT_ALL)
        image = (ETC / 'windows-iq-mapped.bin').read_bytes()
        u.mem_map(WIN_BASE, (len(image) + 0xfff) & ~0xfff, UC_PROT_ALL)
        u.mem_write(WIN_BASE, image)
        u.mem_write(0x600008, b'\2')  # portable memcpy, as native_lsc_worker.c does
        self.syms = {}
        for line in subprocess.run([NM, str(elf)], capture_output=True, text=True, check=True).stdout.splitlines():
            f = line.split()
            if len(f) == 3:
                self.syms[f[2]] = int(f[0], 16)
        self._load(elf)
        self.top, self.free_lists, self.live = HEAP + 16, {}, {}
        self.handles, self.nhandle = {}, 3
        self.files = {}
        self.stubs = {}
        for name in und:
            if name not in ('errno', 'stderr'):
                self._hook(self.syms[name] & ~1, name)
        self._patch_imports()
        assert self.call('drv_init', front) == 0, 'DCC parse failed'

    def _load(self, elf):
        raw = elf.read_bytes()
        phoff, = struct.unpack_from('<I', raw, 28)
        phentsize, phnum = struct.unpack_from('<HH', raw, 42)
        segs = []
        for i in range(phnum):
            t, off, va, _, fsz, msz = struct.unpack_from('<6I', raw, phoff + i * phentsize)
            if t == 1:
                segs.append((off, va, fsz, msz))
        lo = min(s[1] for s in segs) & ~0xfff
        hi = (max(s[1] + s[3] for s in segs) + 0xfff) & ~0xfff
        self.u.mem_map(lo, hi - lo, UC_PROT_ALL)
        for off, va, fsz, msz in segs:
            self.u.mem_write(va, raw[off:off + fsz])

    def _patch_imports(self):
        text = (HERE.parent.parent / 'windows_lsc' / 'win_imports.h').read_text()
        names = dict(re.findall(r'static void (unsupported_\d+)\(void\) \{unsupported\("(\w+)"\);\}', text))
        for i, (rva, target) in enumerate(re.findall(r'\{(0x[0-9a-f]+),\(void\(\*\)\(void\)\)(\w+)\}', text)):
            a = STUB + 4 * i
            self.u.mem_write(a, struct.pack('<I', 0xe12fff1e))
            self._hook(a, names.get(target, target))
            self.u.mem_write(WIN_BASE + int(rva, 16), struct.pack('<I', a))

    def _hook(self, addr, name):
        fn = getattr(self, 'f_' + name.lstrip('_'), None)

        def run(uc, a, s, x):
            if fn is None:
                raise RuntimeError('unsupported import ' + name)
            r = fn(*[uc.reg_read(UC_ARM_REG_R0 + i) for i in range(4)])
            if r is None:
                return
            uc.reg_write(UC_ARM_REG_R0, r & 0xffffffff)
        self.u.hook_add(UC_HOOK_CODE, run, begin=addr, end=addr)

    # ---- memory helpers
    def rd(self, a, n):
        return bytes(self.u.mem_read(a, n))

    def r32(self, a):
        return struct.unpack('<I', self.rd(a, 4))[0]

    def cstr(self, a):
        out = b''
        while b'\0' not in out:
            out += self.rd(a + len(out), 1)
        return out[:-1].decode('latin1')

    def arg(self, i):
        return self.u.reg_read(UC_ARM_REG_R0 + i) if i < 4 else self.r32(self.u.reg_read(UC_ARM_REG_SP) + 4 * (i - 4))

    def alloc(self, n):
        size = (max(n, 1) + 31) & ~15
        if self.free_lists.get(size):
            p = self.free_lists[size].pop()
        else:
            p, self.top = self.top, self.top + size + 16
            assert self.top < HEAP + HEAP_SIZE, 'heap'
        self.live[p] = size
        self.u.mem_write(p, b'\0' * size)
        return p

    # ---- imports
    def f_pool_alloc(self, t, n, tag, _):
        return self.alloc(n)

    def f_pool_free(self, p, *_):
        if p:
            size = self.live.pop(p)
            self.free_lists.setdefault(size, []).append(p)
        return 0
    f_pool_free_tag = f_free = f_pool_free

    def f_malloc(self, n, *_):
        return self.alloc(n)

    def f_calloc(self, n, m, *_):
        return self.alloc(n * m)

    def f_memcpy(self, d, s, n, _):
        if n:
            self.u.mem_write(d, self.rd(s, n))
        return d
    f_memmove = f_aeabi_memcpy = f_aeabi_memcpy4 = f_aeabi_memcpy8 = f_aeabi_memmove = f_memcpy

    def f_memset(self, d, c, n, _):
        if n:
            self.u.mem_write(d, bytes([c & 255]) * n)
        return d

    def f_aeabi_memset(self, d, n, c, _):
        return self.f_memset(d, c, n, 0)
    f_aeabi_memset4 = f_aeabi_memset8 = f_aeabi_memset

    def f_aeabi_memclr(self, d, n, *_):
        return self.f_memset(d, 0, n, 0)
    f_aeabi_memclr4 = f_aeabi_memclr8 = f_aeabi_memclr

    def f_memcmp(self, a, b, n, _):
        x, y = self.rd(a, n), self.rd(b, n)
        return (x > y) - (x < y)

    def f_strlen(self, a, *_):
        return len(self.cstr(a))

    def f_strnlen(self, a, n, *_):
        return min(len(self.cstr(a)), n)

    def f_strcmp(self, a, b, *_):
        x, y = self.cstr(a), self.cstr(b)
        return (x > y) - (x < y)

    def f_strncmp(self, a, b, n, _):
        x, y = self.cstr(a)[:n], self.cstr(b)[:n]
        return (x > y) - (x < y)

    def f_strncpy(self, d, s, n, _):
        self.u.mem_write(d, self.cstr(s).encode('latin1')[:n].ljust(n, b'\0'))
        return d

    def f_isxdigit(self, c, *_):
        return int(chr(c & 255) in '0123456789abcdefABCDEF')

    def f_bounded_copy(self, d, cap, s, n):
        assert n <= cap
        self.f_memcpy(d, s, n, 0)
        return 0

    def f_copy_string(self, d, cap, s, _):
        v = self.cstr(s).encode('latin1')
        assert len(v) < cap
        self.u.mem_write(d, v + b'\0')
        return 0

    def f_copy_string_n(self, d, cap, s, count):
        v = self.cstr(s).encode('latin1')[:count]
        assert len(v) < cap
        self.u.mem_write(d, v + b'\0')
        return 0

    def f_format_string(self, d, *_):
        self.u.mem_write(d, b'\0')
        return 0

    def _divide(self, n, d, signed, bits):
        m = 1 << bits
        if signed:
            n, d = (v - m if v >= m // 2 else v for v in (n, d))
        q = 0 if not d else abs(n) // abs(d) * (1 if (n < 0) == (d < 0) else -1)
        return q % m, (n - q * d) % m

    def _long(self, signed):
        r = self.u.reg_read
        n = r(UC_ARM_REG_R0) | r(UC_ARM_REG_R1) << 32
        d = r(UC_ARM_REG_R2) | r(UC_ARM_REG_R3) << 32
        q, m = self._divide(n, d, signed, 64)
        for reg, v in ((UC_ARM_REG_R0, q), (UC_ARM_REG_R1, q >> 32), (UC_ARM_REG_R2, m), (UC_ARM_REG_R3, m >> 32)):
            self.u.reg_write(reg, v & 0xffffffff)

    def f_aeabi_uldivmod(self, *_):
        self._long(False)

    def f_aeabi_ldivmod(self, *_):
        self._long(True)

    def f_system_property_get(self, k, v, *_):
        s = self.props.get(self.cstr(k), '').encode()
        self.u.mem_write(v, s + b'\0')
        return len(s)

    def f_android_log_print(self, prio, tag, fmt, _):
        self.logs.append(self.cstr(fmt))
        return 0

    def f_fprintf(self, *_):
        return 0

    def f_abort(self, *_):
        raise RuntimeError('abort')

    def f_atoi(self, s, *_):
        m = re.match(r'\s*[+-]?\d+', self.cstr(s))
        return int(m[0]) if m else 0

    def f_clock_gettime(self, c, ts, *_):
        self.u.mem_write(ts, struct.pack('<II', 100, 0))
        return 0

    def _file(self, path):
        name = path.rsplit('/', 1)[1]
        if 'parsed-nvm' in name:
            return synthetic_nvm(self.front)
        p = ETC / name
        if not p.is_file() and FACTORY.name:
            p = FACTORY / name
        return p.read_bytes() if p.is_file() else None

    def f_read_file(self, path, expected, *_):
        data = self._file(self.cstr(path))
        if data is None or len(data) != expected:
            return 0
        p = self.alloc(len(data))
        self.u.mem_write(p, data)
        return p

    def f_fnv(self, p, n, *_):
        h = 2166136261
        for byte in self.rd(p, n):
            h = ((h ^ byte) * 16777619) & 0xffffffff
        return h

    def f_open(self, path, flags, *_):
        name = self.cstr(path)
        if name in self.files:
            data = self.files[name]
        elif 'parsed-nvm' in name:
            data = synthetic_nvm(self.front)
        elif flags & 3:  # written by the engine (bracketing publication)
            data = bytearray()
            self.files[name] = data
        else:
            data = None
        if data is None:
            return -1
        self.nhandle += 1
        self.handles[self.nhandle] = [data, 0]
        return self.nhandle

    def f_fstat(self, fd, st, *_):
        self.u.mem_write(st, struct.pack('<II', 0o100600, len(self.handles[fd][0])))
        return 0

    def f_read(self, fd, p, n, _):
        h = self.handles[fd]
        chunk = h[0][h[1]:h[1] + n]
        h[1] += len(chunk)
        if chunk:
            self.u.mem_write(p, chunk)
        return len(chunk)

    def f_close(self, *_):
        return 0

    def f_pwrite(self, fd, p, n, _):
        h = self.handles[fd]
        off = self.arg(3)
        h[0][off:off + n] = self.rd(p, n)
        return n

    def f_fopen(self, path, *_):
        data = self._file(self.cstr(path))
        if data is None:
            return 0
        self.nhandle += 1
        self.handles[self.nhandle] = [data, 0]
        return self.nhandle

    def f_fseek(self, fd, off, whence, _):
        h = self.handles[fd]
        h[1] = off + (len(h[0]) if whence == 2 else 0)
        return 0

    def f_ftell(self, fd, *_):
        return self.handles[fd][1]

    def f_fread(self, p, size, n, fd):
        return self.f_read(fd, p, size * n, 0) // size

    def f_fclose(self, *_):
        return 0

    def f_unlink(self, *_):
        return 0

    # ---- calling into ARM code
    def call(self, name, *args, budget=200_000_000):
        u = self.u
        sp = STACK - 0x1000 - 4 * max(0, len(args) - 4)
        sp &= ~7
        for i, v in enumerate(args[4:]):
            u.mem_write(sp + 4 * i, struct.pack('<I', v & 0xffffffff))
        for i, v in enumerate(args[:4]):
            u.reg_write(UC_ARM_REG_R0 + i, v & 0xffffffff)
        u.reg_write(UC_ARM_REG_SP, sp)
        u.reg_write(UC_ARM_REG_LR, STOP)
        u.emu_start(self.syms[name] | 1, STOP, count=budget)
        assert u.reg_read(UC_ARM_REG_PC) == STOP, 'budget at %#x' % u.reg_read(UC_ARM_REG_PC)
        return u.reg_read(UC_ARM_REG_R0)
