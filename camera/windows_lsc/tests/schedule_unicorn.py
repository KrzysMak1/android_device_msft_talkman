"""Run the original WinCore decision and counter updates, assuming successful mesh work."""
import struct
import subprocess
import sys

import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn import arm_const as arm

lines = subprocess.check_output([sys.argv[2]], text=True).splitlines()
print(lines.pop())
host = list(map(int, lines))
assert len(host) == 71

pe = pefile.PE(sys.argv[1], fast_load=True)
cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
base = pe.OPTIONAL_HEADER.ImageBase
cpu.mem_map(base, pe.OPTIONAL_HEADER.SizeOfImage)
cpu.mem_write(base, pe.get_memory_mapped_image())
driver, stats, result, scratch, stop = range(0x1000000, 0x1050000, 0x10000)
cpu.mem_map(driver, 0x50000)


def write(addr, value):
    cpu.mem_write(addr, struct.pack('<I', value))


def word(addr):
    return struct.unpack('<I', cpu.mem_read(addr, 4))[0]


def run(pc, obj, results=result):
    for i, value in enumerate((obj, stats, results, 0)):
        cpu.reg_write(arm.UC_ARM_REG_R0 + i, value)
    cpu.reg_write(arm.UC_ARM_REG_SP, stop-16)
    cpu.reg_write(arm.UC_ARM_REG_LR, stop | 1)
    write(stop-16, 0)  # ordinary stage or absent RGBC input
    cpu.emu_start(pc | 1, stop, count=2000)
    assert cpu.reg_read(arm.UC_ARM_REG_PC) == stop


# Missing auxiliary analysis and RGBC. The frame call reads +0xc and +0x1b0.
run(0x49f978, scratch)
p = cpu.reg_read(arm.UC_ARM_REG_R0)
assert word(p+12) == word(p+0x1b0) == 0xffffffff
print('Unicorn 0x49f978: absent scores -1/-1')


def success(uc, pc, size, data):
    # Skip only the expensive run branch, resume at successful counter updates.
    uc.reg_write(arm.UC_ARM_REG_PC, 0x4591d1)


cpu.hook_add(UC_HOOK_CODE, success, begin=0x459004, end=0x459004)
# Run the original AWB completion and results-copy instructions. The
# API getter returns a pointer eight bytes past the object's start.
api, core, config, adapter = (scratch + i*0x1000 for i in range(1, 5))
write(api+4, core)
write(core+4, config)
write(core+0x14, result)
for skipped in (1, 0):
    cpu.mem_write(adapter+0x78, bytes([skipped]))
    write(config+0x90, 9)
    cpu.reg_write(arm.UC_ARM_REG_R8, core)
    cpu.reg_write(arm.UC_ARM_REG_R4, adapter)
    cpu.emu_start(0x452393, 0x4523c6, count=30)
    assert cpu.reg_read(arm.UC_ARM_REG_PC) == 0x4523c6
    cpu.emu_start(0x452b4f, 0x452b7a, count=30)
    assert cpu.reg_read(arm.UC_ARM_REG_PC) == 0x452b7a
    run(0x442e80, api)
    view = cpu.reg_read(arm.UC_ARM_REG_R0)
    assert view == result+8 and word(view+0xbf0) == 9*skipped
print('Unicorn Run3A: 2 AWB counter checks OK')

# The post-pass consumes stack +0x10. The next word is a different field.
write(core+0xc8, config)
write(view+0x704, 91)
for stage in (0, 5):
    write(config+0x3c, stage)
    run(0x442f4c, api)
    cpu.reg_write(arm.UC_ARM_REG_R8, cpu.reg_read(arm.UC_ARM_REG_R0))
    cpu.reg_write(arm.UC_ARM_REG_R0, p)
    cpu.reg_write(arm.UC_ARM_REG_R4, view)
    cpu.reg_write(arm.UC_ARM_REG_R6, core)
    cpu.reg_write(arm.UC_ARM_REG_SP, stop-128)
    cpu.reg_write(arm.UC_ARM_REG_C1_C0_2, 0xf00000)
    cpu.reg_write(arm.UC_ARM_REG_FPEXC, 1 << 30)
    cpu.emu_start(0x45910f, 0x45913a, count=30)
    assert cpu.reg_read(arm.UC_ARM_REG_PC) == 0x45913a
    assert word(stop-128+16) == stage and word(stop-128+20) == 91
print('Unicorn 0x442f4c / 0x45910e: 2 stage argument checks OK')

write(driver+4, scratch)
write(stats+0x124, 256)
write(stats+0x128, 256)
actual = []
for _ in host:
    before = word(driver+0x120)
    run(0x458f10, driver, view)
    actual.append(word(driver+0x120)-before)
diff = sum(a != b for a, b in zip(host, actual))
print(f'Unicorn 0x458f10 stage 0, unskipped: {len(host)} cases, {diff} differences')
assert actual == host

