"""Run from the workspace with the extracted vendor tree and Path A core PE."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn import arm_const as arm

here = Path(__file__).resolve().parent
src = here.parent / 'vendor-tree'
vendor = Path(sys.argv[1]).resolve()
prefix = 'persist.vendor.camera.talkman.re16.'


def donor(role):
    return vendor / 'proprietary/vendor/lib' / f'libchromatix_ov5693_cpp_{role}.so'


def block(role):
    data = donor(role).read_bytes()[0x3004:0x3004 + 0x884c]
    assert len(data) == 0x884c
    return data


def differences(a, b):
    assert len(a) == len(b)
    return sum(x != y for x, y in zip(a, b))


def provider(exe, **properties):
    env = {prefix + k: v for k, v in properties.items()}
    env['ASAN_OPTIONS'] = 'detect_leaks=0'  # LeakSanitizer cannot run under ptrace.
    return subprocess.check_output([exe], env=env)


def check(exe, role):
    subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pthread',
                    *sys.argv[3:], '-I', vendor, '-I', here.parents[1] / 'camera/windows_af/tests/stubs',
                    '-DTALKMAN_CPP_FRONT=1', f'-DTALKMAN_CPP_NAME="{role}"',
                    f'-DTALKMAN_CPP_VIDEO={int(role in ("preview", "video"))}',
                    f'-DTALKMAN_CPP_FILE="{donor(role)}"', here / 'front_cpp.c',
                    src / 'talkman_cpp_chromatix.c', src / 'talkman_cpp_chromatix_data.S',
                    '-o', exe], check=True)
    stock = block(role)
    # Keep the original gap and the eight bytes omitted by legacy frontasf
    # visible even if both provider and expected-copy logic change together.
    prefix_diff, full_diff = (sum(
        differences(stock[a:a+n], reference[a:a+n])
        for a in range(0x13f4, 0x13f4 + 6 * 0x9b0, 0x9b0))
        for n in (0x9a8, 0x9b0))
    assert (prefix_diff, full_diff) == {
        'preview': (0, 0), 'video': (4131, 4139),
        'snapshot': (2703, 2703), 'liveshot': (2703, 2703)}[role]
    assert provider(exe) == provider(exe, frontcpp='20') == stock
    dynamic = provider(exe, cppdyn='1')
    assert provider(exe, cppdyn='1', frontcpp='2') == dynamic
    for mode, asf in [('1', '0'), ('0', '1'), ('1', '1'), ('2', '0'), ('2', '1')]:
        expected = bytearray(stock)
        for i in range(6):
            a = 0x13f4 + i * 0x9b0
            w = 0x6fc0 + i * 0xe0
            if mode == '2' or asf == '1':
                size = 0x9b0 if mode == '2' else 0x9a8
                expected[a:a+size] = reference[a:a+size]
            if mode != '0':
                expected[w:w+0xd8] = reference[w:w+0xd8]
        actual = provider(exe, frontcpp=mode, frontasf=asf)
        diff = differences(actual, expected)
        assert not diff, (role, mode, asf, diff)
    return actual


# Preview is the independent, byte-identical static ASF/WNR reference (row 23).
reference = block('preview')
with tempfile.TemporaryDirectory(dir='/tmp') as tmp:
    results = {role: check(Path(tmp) / role, role)
               for role in ('video', 'snapshot', 'liveshot', 'preview')}
print('4 roles x 9 loads: full provider blocks match')

# Execute the original ASF interpolator with only the chromatix lookup mocked.
pe = pefile.PE(sys.argv[2], fast_load=True)
cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
base = pe.OPTIONAL_HEADER.ImageBase
cpu.mem_map(base, pe.OPTIONAL_HEADER.SizeOfImage)
cpu.mem_write(base, pe.get_memory_mapped_image())
cpu.reg_write(arm.UC_ARM_REG_C1_C0_2, 0xf00000)
cpu.reg_write(arm.UC_ARM_REG_FPEXC, 1 << 30)
context, table, output, obj, getter, stop = range(0x1000000, 0x1060000, 0x10000)
cpu.mem_map(context, 0x60000)
cpu.mem_write(obj, struct.pack('<III', obj, 0, getter | 1))


def lookup(cpu, addr, size, arg):
    reg, value = arg
    cpu.mem_write(cpu.reg_read(reg), struct.pack('<I', value))
    cpu.reg_write(arm.UC_ARM_REG_R0, 0)
    cpu.reg_write(arm.UC_ARM_REG_PC, cpu.reg_read(arm.UC_ARM_REG_LR))


for pc, reg, value in [(0x43c27c, arm.UC_ARM_REG_R0, obj), (getter, arm.UC_ARM_REG_R1, table)]:
    cpu.hook_add(UC_HOOK_CODE, lookup, (reg, value), begin=pc, end=pc)


def interpolate(data, i, ratio):
    cpu.mem_write(table, data)
    cpu.mem_write(output, b'\xa5' * 0x838)
    cpu.reg_write(arm.UC_ARM_REG_SP, stop - 16)
    cpu.reg_write(arm.UC_ARM_REG_LR, stop | 1)
    cpu.reg_write(arm.UC_ARM_REG_S0, struct.unpack('<I', struct.pack('<f', ratio))[0])
    for n, value in enumerate((context, i, i+1, output)):
        cpu.reg_write(arm.UC_ARM_REG_R0 + n, value)
    cpu.emu_start(0x508775, stop, count=50000)
    assert cpu.reg_read(arm.UC_ARM_REG_PC) == stop and cpu.reg_read(arm.UC_ARM_REG_R0) == 0
    return cpu.mem_read(output, 0x838)


cases = mismatches = controls = 0
for i in range(5):
    for ratio in (0, .25, .5, .75, 1):
        expected = interpolate(reference, i, ratio)
        controls += interpolate(block('video'), i, ratio) != expected
        for data in results.values():
            cases += 1
            mismatches += interpolate(data, i, ratio) != expected
print(f'Unicorn 0x508774: {cases} cases, {mismatches} differences, stock video differs in {controls}/25')
assert controls and not mismatches
