"""Characterize the MFT exposure pending gate. No Android physical-frame claim."""
import struct
import sys
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn import arm_const as arm

pe = pefile.PE(sys.argv[1], fast_load=True)
cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
base = pe.OPTIONAL_HEADER.ImageBase
cpu.mem_map(base, pe.OPTIONAL_HEADER.SizeOfImage)
cpu.mem_write(base, pe.get_memory_mapped_image())
owner, output, state, params = range(0x20000000, 0x20004000, 0x1000)
cpu.mem_map(owner, 0x4000)
for i, addr in ((5, output), (6, owner), (8, state), (9, params)):
    cpu.reg_write(arm.UC_ARM_REG_R0+i, addr)


def word(addr, value):
    cpu.mem_write(addr, struct.pack('<I', value))


cases = 0
for current, result in ((0, 0), (42, 0), (42, 41), (42, 42)):
    word(owner+0xe4, current)
    word(params+0x3c, result)
    for count in range(10):
        word(owner+0xe8, count)
        cpu.emu_start(0x1001ebe7, 0x1001ec2c, count=64)
        assert cpu.reg_read(arm.UC_ARM_REG_PC) == 0x1001ec2c
        pending = count < 9 and not (result and result == current)
        assert cpu.mem_read(output+0x29, 1)[0] == pending
        counter, = struct.unpack('<I', cpu.mem_read(owner+0xe8, 4))
        assert counter == (count+1 if pending else 0)
        cases += 1
print(f'Unicorn MFT 0x1001eb48 pending gate: {cases} cases, 0 differences vs ID/10 rule')
