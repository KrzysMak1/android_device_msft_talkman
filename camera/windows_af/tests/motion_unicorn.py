"""Run WinCore's CSettings getter on the worker's video to photo inputs."""
import itertools
import struct
import subprocess
import sys

import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn import arm_const as arm

pe = pefile.PE(sys.argv[1], fast_load=True)
cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
base = pe.OPTIONAL_HEADER.ImageBase
cpu.mem_map(base, pe.OPTIONAL_HEADER.SizeOfImage)
cpu.mem_write(base, pe.get_memory_mapped_image())
obj, stop = 0x1000000, 0x1002000
cpu.mem_map(obj, 0x3000)
blocks = subprocess.check_output([sys.argv[2]])
assert len(blocks) == 128 * 0x3ac
cases = differences = legacy = 0
for i, (opt, photo, before, after) in enumerate(itertools.product(range(4), (0, 2), range(4), range(4))):
    cpu.mem_write(obj, blocks[i*0x3ac:(i+1)*0x3ac])
    cpu.reg_write(arm.UC_ARM_REG_SP, stop-16)
    cpu.reg_write(arm.UC_ARM_REG_LR, stop | 1)
    cpu.reg_write(arm.UC_ARM_REG_R0, obj)
    cpu.emu_start(0x48d611, stop, count=200)
    assert cpu.reg_read(arm.UC_ARM_REG_PC) == stop
    config = cpu.reg_read(arm.UC_ARM_REG_R0)
    assert config == obj+0xbc
    def sample(k):
        valid, x, y, z = struct.unpack('<B3x3f', cpu.mem_read(config+0x54+16*k, 16))
        return (x, y, z) if valid else None
    actual = (sample(0), sample(1))
    expected = ((1, -2, 3) if after & 1 else None, (4, 5, -6) if after & 2 else None)
    if opt == 3:
        cases += 1
        differences += actual != expected
    else:
        assert actual == ((1, 2, 3) if before & 1 else None, (4, 5, 6) if before & 2 else None)
        if opt == 0:
            legacy += actual != expected
print(f'Unicorn 0x48d610: {cases} enabled cases, {differences} differences, '
      f'96 legacy checks OK, unset differs from requested motion in {legacy}/32')
assert not differences and legacy == 30
