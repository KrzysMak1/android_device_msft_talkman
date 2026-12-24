"""C headers of the camera code that hold tables read out of your own Windows 10 Mobile files.

Pure Python 3 standard library. Every function takes the bytes of the Windows file(s) and returns the
exact text of the header the ROM is built with (checked against sha256-manifest.txt by extract_all.py):

  ducati_dcc_tables_h   camera/sensors/ducati/ducati_dcc_tables.h   <- 0A214000.dcc (front camera tuning)
  base_gamma_data_h     camera/windows_gamma/windows_base_gamma_data.h  <- qcCam{rear,front}sensor*.sys
  tone_axis_h           camera/windows_aec/tone_axis.h              <- the same two sensor drivers
  ltm_luts_h            camera/windows_gamma/windows_ltm_luts.h     <- qccamcore8992.sys
  cpp_re16_data_h       vendor/msft/talkman/talkman_cpp_re16_data.h <- qccamrearsensor_primarySMIApp8992.sys
  pdaf_dcc_regs_h       camera/sensors/imx230_long_exposure/pdaf_dcc_regs.h <- 0AEACA05.dcc (rear camera tuning)
  colour_prior          vendor/etc/lumia_colour_prior.bin (binary)  <- ColorData.bin (display calibration)
  cpp_asf_ds_data_h     camera/eis/talkman_asf_ds_data.h <- qccamcore8992.sys, qccamrearsensor_primarySMIApp8992.sys
  (wingen.py, run through GENERATORS) talkman_cpp_n1_data.h,
  talkman_cpp_n1_knots_data.h, talkman_isp_demosaic_data.h
  and talkman_yboost_curve.h

Nothing from Windows is stored in the repository.
"""
import hashlib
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
LTM_TABLES = (('mc', 0x5DDA20, 65, 0x1dcc20), ('sc', 0x5DD548, 64, 0x1dc748), ('ss', 0x5DD790, 65, 0x1dc990),
              # RE16: the remaining static LTM banks of 0x5265c0 (MS, spatial mask, 3x3/1x1 weights)
              ('ms', 0x5DD8D8, 64, None), ('mask', 0x5DD648, 64, None),
              ('weight_3x3', 0x5DD748, 18, None), ('weight_1x1', 0x5DD9D8, 18, None))


def ltm_luts_h(core_sys):
    image = winfw.pe_map(core_sys, 'full')
    pe = struct.unpack_from('<I', image, 0x3c)[0]
    base = struct.unpack_from('<I', image, pe + 24 + 28)[0]
    out = ['#ifndef TALKMAN_WINDOWS_LTM_LUTS_H', '#define TALKMAN_WINDOWS_LTM_LUTS_H', '#include <stdint.h>']
    for name, va, count, fileoff in LTM_TABLES:
        values = struct.unpack_from('<%dI' % count, image, va - base)
        if fileoff is None:
            out.append('/* qccamcore8992.sys VA 0x%x */' % va)
        else:
            out.append('/* qccamcore8992.sys 0x%x */' % fileoff)
        out.append('static const uint32_t windows_ltm_%s[%d] = {' % (name, count))
        for i in range(0, count, 8):
            out.append('    ' + ', '.join('0x%xu' % v for v in values[i:i + 8]) + ',')
        out.append('};')
    out.append('#endif')
    return ('\n'.join(out) + '\n').encode('ascii')


# ------------------------------------------------------------------ RE16 CPP ASF/WNR (rear sensor driver)

# The CPP block the rear sensor driver returns for command 0x72 (version 0x0304, 0x884c bytes).
CPP_BLOCK_FILE_OFFSET = 0x47aa8
CPP_BLOCK_SIZE = 0x884c
CPP_BLOCK_SHA256 = 'c1a677823e8cbdccb9590272239a989f1558807c87111135d6af93c2f338a722'


def cpp_re16_data_h(rear_sys):
    block = rear_sys[CPP_BLOCK_FILE_OFFSET:CPP_BLOCK_FILE_OFFSET + CPP_BLOCK_SIZE]
    if hashlib.sha256(block).hexdigest() != CPP_BLOCK_SHA256:
        raise ValueError('unexpected CPP block in the rear sensor driver')
    out = [
        '/* Generated by extract/wintables.py (cpp_re16_data_h).',
        ' * qccamrearsensor_primarySMIApp8992.sys CPP provider (command 0x72).',
        ' * Words encode little-endian trigger pairs, coefficients and LUT samples. */',
        '#ifndef TALKMAN_CPP_RE16_DATA_H',
        '#define TALKMAN_CPP_RE16_DATA_H',
        '#include <stdint.h>',
    ]
    for name, offset, stride, count in (('asf', 0x13f4, 0x9b0, 0x9a8), ('wnr', 0x6fc0, 0xe0, 0xd8)):
        out.append('static const uint32_t re16_%s_rows[6][0x%x / 4] = {' % (name, count))
        for row in range(6):
            words = struct.unpack_from('<%dI' % (count // 4), block, offset + row * stride)
            out.append('    {')
            for i in range(0, len(words), 8):
                out.append('        ' + ', '.join('0x%08xu' % v for v in words[i:i + 8]) + ',')
            out.append('    },')
        out.append('};')
    out.append('#endif')
    return ('\n'.join(out) + '\n').encode('ascii')


# The fifth ASF 9x9 filter the CPP packer of qccamcore8992.sys (0x5091bc) uses instead of the tuned
# one when m_dsRatio is below 0.7: 15 signed 16-bit taps at this address.
ASF_DS_TABLE_VA = 0x5dd3b0
# Multiplicity of each of the 15 taps in the octant symmetric 9x9 filter (corner first, centre last).
ASF_DS_WEIGHTS = (4, 8, 8, 8, 4, 4, 8, 8, 4, 4, 8, 4, 4, 4, 1)


def cpp_asf_ds_data_h(core_sys, rear_sys):
    pe = struct.unpack_from('<I', core_sys, 0x3c)[0]
    image_base, = struct.unpack_from('<I', core_sys, pe + 24 + 28)
    table = struct.unpack_from('<15h', winfw.pe_map(core_sys, 'full'), ASF_DS_TABLE_VA - image_base)
    block = rear_sys[CPP_BLOCK_FILE_OFFSET:CPP_BLOCK_FILE_OFFSET + CPP_BLOCK_SIZE]
    if hashlib.sha256(block).hexdigest() != CPP_BLOCK_SHA256:
        raise ValueError('unexpected CPP block in the rear sensor driver')
    tuned = []
    for row in range(6):
        taps = struct.unpack_from('<15h', block, 0x13f4 + row * 0x9b0 + 0x11c)
        if taps not in tuned:
            tuned.append(taps)
    for taps in [table] + tuned:
        if sum(w * t for w, t in zip(ASF_DS_WEIGHTS, taps)) or not all(-2048 <= t < 2048 for t in taps):
            raise ValueError('unexpected ASF 9x9 filter')

    def c(taps):
        return '{' + ', '.join(str(t) for t in taps) + '}'

    return '\n'.join([
        '/* Generated by extract/wintables.py (cpp_asf_ds_data_h) from your own Windows files:',
        ' * qccamcore8992.sys 0x5dd3b0 (packer 0x5091bc) and the tuned fifth filters of the rows of',
        ' * qccamrearsensor_primarySMIApp8992.sys (CPP provider, command 0x72). */',
        '#ifndef TALKMAN_ASF_DS_DATA_H',
        '#define TALKMAN_ASF_DS_DATA_H',
        '#include <stdint.h>',
        'static const int16_t talkman_asf_ds_filter[15] = %s;' % c(table),
        'static const int16_t talkman_asf_tuned_filters[%d][15] = {' % len(tuned),
    ] + ['    %s,' % c(t) for t in tuned] + [
        '};',
        '#endif',
        '',
    ]).encode('ascii')


# ------------------------------------------------------------------ RE16 PDAF registers (rear DCC)

# (address, comment before it) in the order of Windows block 0x0000; the values come from the DCC.
PDAF_BLOCK0_REGS = (
    (0x3a27, 'Readout / binning / PD block 0x3a21..0x3a39 (absent in Clark)'), (0x3a28, None),
    (0x3a29, None), (0x3a2a, None), (0x3a2b, None), (0x3a2c, None), (0x3a2d, None), (0x3a2e, None),
    (0x6914, '0x6914 toggles 1:1 with 0x31e0 across Windows 0xff00..0xff11'), (0x3050, None),
    (0x6902, None), (0x6915, None),
    (0x3000, 'Mode control interleaved with 0x3121/0x3123 in Windows block 0'), (0x3001, None),
    (0x3004, None), (0x30a2, None),
)
PDAF_MODE_REGS = (0x3000, 0x3001, 0x3013, 0x6914)


def _dcc_all_blocks(data):
    if len(data) < 60 or struct.unpack_from('>II', data) != (31, len(data)):
        raise ValueError('not a DCC file')
    count = struct.unpack_from('<I', data, 52)[0]
    offset = 56 + count * 6
    blocks = {}
    for index in range(count):
        kind, size = struct.unpack_from('>HI', data, 56 + index * 6)
        if size <= 0 or offset + size > len(data) - 4:
            raise ValueError('bad DCC block')
        blocks.setdefault(kind, data[offset:offset + size])
        offset += size
    if offset != len(data) - 4:
        raise ValueError('DCC has unassigned bytes')
    return blocks


def pdaf_dcc_regs_h(rear_dcc):
    block = _dcc_all_blocks(rear_dcc).get(0x0000)
    if block is None or len(block) % 3:
        raise ValueError('rear DCC block 0x0000 missing or not a register list')
    regs = {}
    for i in range(0, len(block), 3):        # big-endian 16-bit address, 8-bit value; last write wins
        address, value = struct.unpack_from('>HB', block, i)
        regs[address] = value
    wanted = [a for a, _ in PDAF_BLOCK0_REGS] + list(PDAF_MODE_REGS)
    if any(a not in regs for a in wanted):
        raise ValueError('rear DCC block 0x0000 lacks a PDAF register')
    out = [
        '/* Generated by extract/wintables.py (pdaf_dcc_regs_h) from Windows 0AEACA05.dcc block 0x0000.',
        ' * Included by pdaf_sensor_regs.h after struct talkman_pdaf_reg_kv. */',
        '#ifndef TALKMAN_PDAF_DCC_REGS_H',
        '#define TALKMAN_PDAF_DCC_REGS_H',
        '/* Windows 0AEACA05.dcc block 0x0000 [351..379] registers absent or differing',
        ' * in Clark init[0..1] / mode[0..4]. Order preserves Windows block-0 order. */',
        'static const struct talkman_pdaf_reg_kv talkman_pdaf_dcc_block0_regs[] = {',
    ]
    for address, comment in PDAF_BLOCK0_REGS:
        if comment:
            out.append('    /* %s */' % comment)
        out.append('    {0x%04x, 0x%02x},' % (address, regs[address]))
    out += [
        '};',
        '/* Non-HDR mode-level overrides so Clark mode[0..4] does not overwrite',
        ' * 0x3000 / 0x3001 / 0x3013 with its own values, and 0x6914 matching 0x31e0',
        ' * in Windows 0xff00..0xff10. */',
        'static const struct talkman_pdaf_reg_kv talkman_pdaf_dcc_mode_regs[] = {',
    ]
    for address in PDAF_MODE_REGS:
        out.append('    {0x%04x, 0x%02x},' % (address, regs[address]))
    out += ['};', '#endif']
    return ('\n'.join(out) + '\n').encode('ascii')


def colour_prior(data):
    """"LCP1", 33 floats (generic panel fit), 33x33 floats (its covariance), 256 XYZ (generic grey ramp)."""
    theta = struct.unpack_from('<33f', data, 128999)
    cov = struct.unpack_from('<1089f', data, 129134)
    ramp = [struct.unpack_from('<6f', data, 117271 + 24 * i) for i in range(256)]
    # the offsets belong to one ColorData.bin version: refuse anything that does not look right
    if (any(ramp[i][:3] != (i, i, i) for i in range(256))
            or not all(0.5 < theta[11 * c + 1 + c] < 1.2 for c in range(3))
            or not all(cov[m * 33 + n] == cov[n * 33 + m] for m in range(33) for n in range(33))
            or not all(cov[m * 34] >= 0 for m in range(33))):
        raise ValueError('unexpected ColorData.bin layout')
    return (b'LCP1' + struct.pack('<33f', *theta) + struct.pack('<1089f', *cov)
            + b''.join(struct.pack('<3f', *r[3:]) for r in ramp))


def _wingen(name):
    def run(*files):
        import wingen                  # needs the Python package "unicorn" for cpp/demosaic
        return getattr(wingen, name)(*files)
    return run


GENERATORS = {
    'cppn1': _wingen('cpp_n1_data_h'),
    'cppn1k': _wingen('cpp_n1_knots_data_h'),
    'demosaic': _wingen('isp_demosaic_data_h'),
    'yboost': _wingen('yboost_curve_h'),
    'ducati': ducati_dcc_tables_h,
    'gamma': base_gamma_data_h,
    'tone': tone_axis_h,
    'ltm': ltm_luts_h,
    'cpp': cpp_re16_data_h,
    'asfds': cpp_asf_ds_data_h,
    'pdaf': pdaf_dcc_regs_h,
    'colour': colour_prior,
}
