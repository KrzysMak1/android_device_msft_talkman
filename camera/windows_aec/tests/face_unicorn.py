"""Compare consecutive valid Clark events with the original MFT tracker."""
import random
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
cpu.reg_write(arm.UC_ARM_REG_C1_C0_2, 0xf00000)
cpu.reg_write(arm.UC_ARM_REG_FPEXC, 1 << 30)
obj, info, rect, stop = range(0x20000000, 0x20004000, 0x1000)
cpu.mem_map(obj, 0x4000)
cpu.mem_write(obj+0xd4, struct.pack('<II', 1000, 800))
cpu.mem_write(obj+0xe0, struct.pack('<I', info))
rng = random.Random(950)
events = [[(100, 100, 100, 100)], [(100, 100, 100, 100), (465, 365, 70, 70)]]
for n in range(700):
    boxes = []
    for _ in range(1+n%7):
        x, y = rng.randrange(1000), rng.randrange(800)
        boxes.append((x, y, rng.randint(1, 1000-x), rng.randint(1, 800-y)))
    events.append(boxes)
# Change PP crop once, then interleave an out-of-crop, high-area face
# with valid faces. The MFT receives only the independently filtered list.
events.append([])
for n in range(120):
    boxes = []
    for _ in range(1+n%6):
        x, y = rng.randrange(100, 900), rng.randrange(100, 700)
        boxes.append((x, y, rng.randint(1, 900-x), rng.randint(1, 700-y)))
    boxes.insert(n % len(boxes), (99, 100, 801, 600))
    events.append(boxes)
inputs = []
expected = []
cropped = False
for boxes in events:
    inputs.append(str(len(boxes)))
    if not boxes:
        cpu.mem_write(obj+0x11c, bytes(12))
        cropped = True
        continue
    for x, y, w, h in boxes:
        inputs.append(f'{x} {y} {w} {h}')
    if cropped:
        boxes = [(x,y,w,h) for x,y,w,h in boxes
                 if 100 <= x and x+w <= 900 and 100 <= y and y+h <= 700]
    cpu.mem_write(info, struct.pack('<II', rect, len(boxes)))
    for i, (x, y, w, h) in enumerate(boxes):
        cpu.mem_write(rect+16*i, struct.pack('<4I', x, y, x+w, y+h))
    cpu.reg_write(arm.UC_ARM_REG_SP, stop-16)
    cpu.reg_write(arm.UC_ARM_REG_LR, stop | 1)
    cpu.reg_write(arm.UC_ARM_REG_R0, obj)
    cpu.emu_start(0x1002ac91, stop, count=5000)
    assert cpu.reg_read(arm.UC_ARM_REG_PC) == stop
    expected.append(struct.unpack('<II', cpu.mem_read(obj+0x120, 8)))
output = subprocess.check_output([sys.argv[2]], input='\n'.join(inputs)+'\n', text=True).splitlines()
print(output[0])
actual = [tuple(map(int, line.split())) for line in output[1:]]
assert len(actual) == len(expected)
delta = sum(a != b for a, b in zip(actual, expected))
print(f'Unicorn 0x1002ac90: {len(expected)} center comparisons, {delta} differences')
assert not delta
