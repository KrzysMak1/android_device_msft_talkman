"""C headers of the camera code that hold tables read out of your own Windows 10 Mobile files.

Pure Python 3 standard library. Every function takes the bytes of the Windows file(s) and returns the
exact text of the header the ROM is built with (checked against sha256-manifest.txt by extract_all.py):

  ducati_dcc_tables_h   camera/sensors/ducati/ducati_dcc_tables.h   <- 0A214000.dcc (front camera tuning)
  base_gamma_data_h     camera/windows_gamma/windows_base_gamma_data.h  <- qcCam{rear,front}sensor*.sys
  tone_axis_h           camera/windows_aec/tone_axis.h              <- the same two sensor drivers
  ltm_luts_h            camera/windows_gamma/windows_ltm_luts.h     <- qccamcore8992.sys

Nothing from Windows is stored in the repository.
"""
import struct

import winfw

CHROMATIX_FILE_OFFSET = 0x502f8     # the "Chromatix" block inside both sensor drivers (.data section)
CHROMATIX_SIZE = 0xE854


# ------------------------------------------------------------------ Ducati


def _dcc_blocks(data):
    if len(data) < 60 or struct.unpack_from('>II', data) != (31, len(data)):
        raise ValueError('not a DCC file')
    count = struct.unpack_from('<I', data, 52)[0]
    if count != 19:
        raise ValueError('unexpected DCC block count %d' % count)
    offset = 56 + count * 6
    blocks = []
    for index in range(count):
        kind, size = struct.unpack_from('>HI', data, 56 + index * 6)
        if size <= 0 or offset + size > len(data) - 4:
            raise ValueError('bad DCC block')
        blocks.append((kind, data[offset:offset + size]))
        offset += size
    if offset != len(data) - 4:
        raise ValueError('DCC has unassigned bytes')
    return blocks


def ducati_dcc_tables_h(dcc):
    """Register tables (805 init registers, 8 modes x 49) of the Ducati front sensor from 0A214000.dcc."""
    header = [
        '/* Generated from original Ducati Windows DCC. No schematic included. */',
        '/* See dcc-register-manifest.json for exact offsets and hashes. */',
        '#ifndef DUCATI_DCC_TABLES_H', '#define DUCATI_DCC_TABLES_H',
    ]
    seen = {}
    for kind, raw in _dcc_blocks(dcc):
        if not (kind in (0, 1, 2, 4, 5) or 0xff00 <= kind <= 0xff07):
            continue
        if len(raw) % 3 or raw[-3:] != b'\0\0\0':
            raise ValueError('bad DCC register block %#x' % kind)
        regs = [struct.unpack_from('>HB', raw, pos) for pos in range(0, len(raw) - 3, 3)]
        if any(address == 0 for address, _v in regs):
            raise ValueError('bad DCC register address')
        seen[kind] = regs
        name = {0: 'init', 1: 'block_1', 2: 'block_2', 4: 'block_4', 5: 'limits'}.get(kind, 'mode_%d' % (kind - 0xff00))
        if not regs:
            header.append('/* Ducati %s: empty DCC register list. */' % name)
            continue
        header.append('static struct ducati_reg ducati_dcc_%s[] = {' % name)
        header.extend('    {0x%04x, 0x%02x, 0},' % reg for reg in regs)
        header.append('};')
    if len(seen.get(0, ())) != 805 or any(len(seen.get(0xff00 + i, ())) != 49 for i in range(8)):
        raise ValueError('unexpected number of Ducati registers (wrong DCC file?)')
    header += ['#endif', '']
    return '\n'.join(header).encode('ascii')


# ------------------------------------------------------- sensor drivers


def _chromatix(sys_bytes):
    blob = sys_bytes[CHROMATIX_FILE_OFFSET:CHROMATIX_FILE_OFFSET + CHROMATIX_SIZE]
    if len(blob) != CHROMATIX_SIZE or blob[:2] != b'\x04\x03':
        raise ValueError('not the expected camera sensor driver (no Chromatix block at 0x502f8)')
    return blob


def _downsample(values):
    # the original driver's 512 -> 256 sample smoothing (14-bit in, 12-bit out)
    samples = [n << 2 for n in values[::2]]
    for _ in range(2):
        samples = [values[0] << 2, *((a + b) >> 1 for a, b in zip(samples, samples[2:])), values[-1] << 2]
    return [n >> 4 for n in samples]


def base_gamma_data_h(rear_sys, front_sys):
    out = ['/* Lokalny eksport R01. Źródło 0x502f8 w obu sterownikach sensorów. */',
           'static const uint16_t windows_base_gamma[2][3][768] = {']
    for blob in (_chromatix(rear_sys), _chromatix(front_sys)):
        out.append('  {')
        for start in (0x4234, 0x4E34, 0x5A34):
            out.append('    {')
            flat = []
            for channel in range(3):
                values = struct.unpack_from('<512H', blob, start + channel * 0x400)
                if any(n > 16383 for n in values):
                    raise ValueError('gamma sample out of range')
                flat += _downsample(values)
            for i in range(0, len(flat), 16):
                out.append('      ' + ', '.join(map(str, flat[i:i + 16])) + ',')
            out.append('    },')
        out.append('  },')
    out.append('};')
    return ('\n'.join(out) + '\n').encode('utf-8')


def tone_axis_h(rear_sys, front_sys):
    rear, front = _chromatix(rear_sys), _chromatix(front_sys)
    count = struct.unpack_from('<H', rear, 0x7e2e)[0]
    start, end = 0x7e38, 0x7e38 + count * 8
    if count != 394 or rear[0x7e2e:0x7e30] != front[0x7e2e:0x7e30] or rear[start:end] != front[start:end]:
        raise ValueError('tone table differs between the two sensor drivers')
    rows = list(struct.iter_unpack('<H2xI', rear[start:end]))
    out = ['/* Generated locally by toneidx2/tools/extract_axis.py. */',
           '#ifndef TALKMAN_WINDOWS_TONE_AXIS_H\n#define TALKMAN_WINDOWS_TONE_AXIS_H',
           'static const struct tone_row tone_axis[] = {']
    for pos in range(0, count, 4):
        out.append('    ' + ' '.join('{%d, %d},' % row for row in rows[pos:pos + 4]))
    out.append('};\n#endif')
    return ('\n'.join(out) + '\n').encode('ascii')


# ------------------------------------------------------------- LTM LUTs

# (name, virtual address in qccamcore8992.sys, entries, file offset used in the comment)
LTM_TABLES = (('mc', 0x5DDA20, 65, 0x1dcc20), ('sc', 0x5DD548, 64, 0x1dc748), ('ss', 0x5DD790, 65, 0x1dc990))


def ltm_luts_h(core_sys):
    image = winfw.pe_map(core_sys, 'full')
    pe = struct.unpack_from('<I', image, 0x3c)[0]
    base = struct.unpack_from('<I', image, pe + 24 + 28)[0]
    out = ['#ifndef TALKMAN_WINDOWS_LTM_LUTS_H', '#define TALKMAN_WINDOWS_LTM_LUTS_H', '#include <stdint.h>']
    for name, va, count, fileoff in LTM_TABLES:
        values = struct.unpack_from('<%dI' % count, image, va - base)
        out.append('/* qccamcore8992.sys 0x%x */' % fileoff)
        out.append('static const uint32_t windows_ltm_%s[%d] = {' % (name, count))
        for i in range(0, count, 8):
            out.append('    ' + ', '.join('0x%xu' % v for v in values[i:i + 8]) + ',')
        out.append('};')
    out.append('#endif')
    return ('\n'.join(out) + '\n').encode('ascii')


GENERATORS = {
    'ducati': ducati_dcc_tables_h,
    'gamma': base_gamma_data_h,
    'tone': tone_axis_h,
    'ltm': ltm_luts_h,
}
