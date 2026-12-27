"""Compare live worker replies with direct WinCore lux calls on known exposure rows."""
import os
import struct
import tempfile
from unicorn.arm_const import UC_ARM_REG_S0
from armhost import Host

axis_dir = os.environ['TALKMAN_TONE_AXIS_DIR']
key = 'persist.vendor.camera.talkman.re16.toneidx'
cases = 0
for front in (0, 1):
    with tempfile.TemporaryDirectory(dir='/tmp') as tmp:
        h = Host(front, {key: '2'}, tmp, axis_dir)
        direct = h.alloc(0x9000)
        h.syms['lux'] = 0x64054c
        # Diagnostic target and 3-frame policy are NOT 1:1 with Windows.
        h.u.mem_write(direct + 0x745, bytes([50]))
        h.u.mem_write(direct + 0x8e48, struct.pack('<I', 256))
        rows = [0, 70, 120, 180, 240, 300, 360, 393] * 2
        for n, row in enumerate(rows):
            level = (1, 25, 50, 90, 150, 200, 230, 15)[n % 8]
            packed = h.call('drv_tone', n+10, level, row, 1+n%2)
            assert packed & 0x80000000, (front, n, hex(packed))
            qc = h.call('drv_shadow')
            assert h.r32(qc + 0x7a4) == row
            # Bypass the ring for the independent call. Feed the expected delayed row.
            h.u.mem_write(direct + 0x7a4, struct.pack('<I', rows[n-3] if n >= 3 else row))
            h.u.mem_write(direct + 0x8144, h.rd(qc + 0x8144, 1024))
            h.call('lux', direct)
            lux, = struct.unpack('<f', struct.pack('<I', h.u.reg_read(UC_ARM_REG_S0)))
            assert packed == 0x80000000 | int(lux + .5), (front, n, lux, hex(packed))
            cases += 1
        for mode in ('', '1', '22'):
            h.props[key] = mode
            packed = h.call('drv_tone', 30, 50, 180, 1)
            assert bool(packed) == (mode == '1' and not front)
print(f'Unicorn 0x64054c: {cases} worker vs direct cases, 0 differences; 6 legacy gates OK')
