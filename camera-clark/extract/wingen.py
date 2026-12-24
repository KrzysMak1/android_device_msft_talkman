"""Camera tuning headers that need the original Windows code to run (Unicorn, like lcmgen.py).

  cpp_n1_data_h          vendor/msft/talkman/talkman_cpp_n1_data.h
                         <- qccamcore8992.sys, 0AEACA05.dcc (rear), 0A214001.dcc (front):
                         six-gain ASF 9x9, WNR and TNR rows of the CPP, converted to the Clark layout
  cpp_n1_knots_data_h    vendor/msft/talkman/talkman_cpp_n1_knots_data.h
                         <- the same three files: a second set of WNR and TNR rows with the
                         gain knots placed where the Windows curves bend (re16.cppknots=1)
  isp_demosaic_data_h    vendor/msft/talkman/talkman_isp_demosaic_data.h
                         <- qccamcore8992.sys, 0AEACA05.dcc: the 376-byte demosaic override
  yboost_curve_h         camera/QCamera2/HAL3/talkman_yboost_curve.h <- Icaros.dll

Nothing from Windows is stored in the repository.
"""
import math
import struct

import winfw

# 6 operating knots spanning 1x..32x total gain (matching Clark 6-row CPP tables).
# In Clark CPP (gain_start, gain_end), row i interpolates to row i+1 across [start, end).
KNOTS = [
    (1.0,  2.0,  250, 262,  256,  256),
    (2.0,  4.0,  285, 297,  512,  256),
    (4.0,  8.0,  305, 317, 1024,  256),
    (8.0, 16.0,  380, 392, 2048,  256),
    (16.0, 32.0, 395, 407, 2048,  512),
    (32.0, 64.0, 420, 432, 2048, 1024),
]

# WNR/TNR rows for re16.cppknots=1: (start, end) is the trigger pair of the row in the
# Clark table, the third value is the total gain the Windows AutoTuner is evaluated at.
# The CPP holds a row from the end of the previous pair up to its own start, then
# interpolates to the next row up to its end. The positions minimise the largest
# relative error of the noise filter words over 1x..16x (both cameras, WNR and TNR
# alike); the Windows curves stop changing at 16x.
KNOTS_WINDOWS = [
    (1.0, 2.5, 1),
    (3.0, 4.0, 3),
    (4.0, 6.0, 4),
    (6.0, 8.0, 6),
    (8.0, 16.0, 8),
    (16.0, 32.0, 16),
]

TNR_EDGE_CONST = 53.46118010087111




def _emulator(core_sys, dcc):
    """Original DCC parser and AutoTuner of qccamcore8992.sys, as in lcmgen.py."""
    import lcmgen
    d = lcmgen.Emu(winfw.pe_map(core_sys, 'full'))
    wrapper = d.call(0x456C88)
    parser = d.r32(wrapper + 4)
    buf = d.alloc(len(dcc))
    d.u.mem_write(buf, dcc)
    if d.call(0x49B348, parser, buf, len(dcc), 0, budget=80_000_000):
        raise ValueError('the original parser refused this .dcc file')
    out_ptr = d.alloc(8)
    if d.call(0x446B4C, d.r32(parser + 0x10), 6, out_ptr):
        raise ValueError('tuning block 6 missing')
    hw_iq_obj = d.r32(out_ptr)
    at_obj = d.alloc(0x200)
    d.u.mem_write(at_obj + 0x0C, b"\x01")
    d.w32(at_obj, 0x5E90A8)
    if (d.call(0x457960, at_obj, 0x10000001, 0x10100003, budget=30_000_000) or
            d.call(0x450614, at_obj, budget=30_000_000)):
        raise ValueError('AutoTuner setup failed')
    vec = d.r32(at_obj + 0x10)
    blocks = [d.r32(d.r32(vec + 0x0C) + i * 4) for i in range(d.r32(vec + 8))]
    return d, hw_iq_obj, blocks


def make_autotuner(core_sys, dcc, is_rear):
    d, hw_iq_obj, block_list = _emulator(core_sys, dcc)
    blocks = {}
    for blk in block_list:
        vt = d.r32(blk)
        s6 = d.r32(vt + 24) & ~1
        if s6 in (0x46d9bc, 0x475664, 0x46fd48):
            sh = d.alloc(0x140)
            d.call(d.r32(vt + 12) & ~1, blk, sh)
            sz = d.r32(sh + 16)
            buf = d.alloc(sz)
            d.w32(sh + 0x80, buf)
            d.call(d.r32(vt + 16) & ~1, blk, sh, budget=5_000_000)
            blocks[s6] = (blk, sh, buf, sz)
    dcc_holder = d.alloc(0x20)
    d.w32(dcc_holder + 4, hw_iq_obj)
    cresults_dummy, sub50, sub58, sub70, inp = (
        d.alloc(0x2000), d.alloc(0x2000), d.alloc(0x2000), d.alloc(0x2000), d.alloc(0x100)
    )

    def run(s6, ag, dg, r2=0, uc=0):
        blk, sh, buf, sz = blocks[s6]
        d.u.mem_write(inp, b"\x00" * 0x100)
        d.w32(inp + 0x04, uc)
        d.w32(inp + 0x0C, 33333)
        d.w32(inp + 0x10, ag)
        d.w32(inp + 0x14, dg)
        d.w32(inp + 0x18, 256)
        d.w32(inp + 0x1C, dcc_holder)
        d.u.mem_write(inp + 0x20, b"\x01")
        if is_rear:
            d.w32(inp + 0x24, 5344); d.w32(inp + 0x28, 3744)
            d.w32(inp + 0x2C, 2672); d.w32(inp + 0x30, 1504)
            d.w32(inp + 0x34, 1920); d.w32(inp + 0x38, 1080)
        else:
            d.w32(inp + 0x24, 2592); d.w32(inp + 0x28, 1944)
            d.w32(inp + 0x2C, 2592); d.w32(inp + 0x30, 1944)
            d.w32(inp + 0x34, 1280); d.w32(inp + 0x38, 960)
        d.w32(inp + 0x48, cresults_dummy)
        d.w32(inp + 0x50, sub50)
        d.u.mem_write(inp + 0x54, b"\x1e")
        d.w32(inp + 0x58, sub58)
        d.w32(inp + 0x70, sub70)
        d.call(s6, blk, sh, r2, inp, budget=5_000_000)
        assert (d.r32(sh + 4) & 1) == 1
        return bytes(d.u.mem_read(buf, sz))

    return run


def asf_s6_to_row(asf, g0, g1, lux0, lux1):
    assert len(asf) == 0x9a4
    row = bytearray(0x9b0)
    struct.pack_into("<2f2I", row, 0x000, g0, g1, lux0, lux1)
    row[0x010:0x014] = asf[0x000:0x004]
    row[0x014:0x170] = asf[0x840:0x99c]  # 348 B: flags, 4x25 kernels, coring
    row[0x170:0x970] = asf[0x040:0x840]  # 2048 B: 8x64 float LUTs
    row[0x970:0x974] = asf[0x024:0x028]  # radial_activity_adj (7.96f)
    row[0x974:0x978] = asf[0x9a0:0x9a4]  # 128
    row[0x978:0x97c] = asf[0x99c:0x9a0]  # 0
    row[0x97c:0x994] = asf[0x00c:0x024]  # 1.0f, 6, 1.0f, 6, 127, -128
    row[0x994:0x9a4] = asf[0x028:0x038]  # 2.0f, 10000, 15.93f, 255
    row[0x9a4:0x9a8] = asf[0x004:0x008]  # 0
    row[0x9a8:0x9b0] = asf[0x038:0x040]  # 2 Q4 tail floats (0, 0)
    return bytes(row)


def decode_hw420(buf96):
    edges = [list(struct.unpack_from("<4I", buf96, p * 16)) for p in range(3)]
    thresh = [list(struct.unpack_from("<5H", buf96, 0x30 + p * 10)) for p in range(3)]
    whw = [list(buf96[0x4e + p * 5 : 0x4e + (p + 1) * 5]) for p in range(3)]
    return edges, thresh, whw


def hw420_to_row(buf96, g0, g1, lux0, lux1, is_tnr):
    edges, thresh, whw = decode_hw420(buf96)
    row = bytearray(0xe0)
    struct.pack_into("<2f2I", row, 0, g0, g1, lux0, lux1)

    scale_y = [1.0] * 4
    scale_c = [1.0] * 4
    noise_y = [max(1e-4, thresh[0][b] / 16.0) for b in range(4)]
    noise_cb = [max(1e-4, thresh[1][b] / 16.0) for b in range(4)]
    noise_cr = [max(1e-4, thresh[2][b] / 16.0) for b in range(4)]

    soft_y, soft_c = [], []
    for b in range(4):
        if is_tnr:
            # Clark cpp_tnr_params_interpolate (0x1ca8a..0x1caae) + cpp_create_frame_message_1_8 (0x1b8bc..0x1b8e0):
            # edge_hw[p][b] = round((256 if b==3 else 1024) * 53.46118010087111 / (soft * noise))
            K = (256.0 if b == 3 else 1024.0) * TNR_EDGE_CONST
            s_y = K / (edges[0][b] * noise_y[b]) if edges[0][b] > 0 else 100.0
            sc_cb = K / (edges[1][b] * noise_cb[b]) if edges[1][b] > 0 else 100.0
            sc_cr = K / (edges[2][b] * noise_cr[b]) if edges[2][b] > 0 else 100.0
            s_c = math.sqrt(sc_cb * sc_cr)
        else:
            # Clark cpp_prepare_bf_info (0x120fc..0x1214c) + WinCore 0x5062c4:
            # edge_hw[p][b] = round((64/3) / (sqrt(soft/1.31) * noise) * (1/4 if b==3 else 1/9) * 1024)
            K = (64.0 / 3.0) * (0.25 if b == 3 else 1.0 / 9.0) * 1024.0
            s_y = 1.31 * (K / (edges[0][b] * noise_y[b])) ** 2 if edges[0][b] > 0 else 100.0
            sc_cb = 1.31 * (K / (edges[1][b] * noise_cb[b])) ** 2 if edges[1][b] > 0 else 100.0
            sc_cr = 1.31 * (K / (edges[2][b] * noise_cr[b])) ** 2 if edges[2][b] > 0 else 100.0
            s_c = math.sqrt(sc_cb * sc_cr)
        soft_y.append(s_y)
        soft_c.append(s_c)

    blend_y = [max(0.0, min(1.0, 1.0 - whw[0][b] / 16.0)) for b in range(4)]
    blend_c = [max(0.0, min(1.0, 1.0 - 0.5 * (whw[1][b] + whw[2][b]) / 16.0)) for b in range(4)]

    struct.pack_into("<4f", row, 0x20, *noise_y)
    struct.pack_into("<4f", row, 0x40, *noise_cb)
    struct.pack_into("<4f", row, 0x60, *noise_cr)
    struct.pack_into("<4f", row, 0x70, *scale_y)
    struct.pack_into("<4f", row, 0x80, *scale_c)
    struct.pack_into("<4f", row, 0x90, *soft_y)
    struct.pack_into("<4f", row, 0xa0, *soft_c)
    struct.pack_into("<4f", row, 0xb0, *blend_y)
    struct.pack_into("<4f", row, 0xc0, *blend_c)

    sc_cb4 = thresh[1][4] / (16.0 * (noise_cb[3] * 0.5)) if noise_cb[3] > 0 else 1.0
    sc_cr4 = thresh[2][4] / (16.0 * (noise_cr[3] * 0.5)) if noise_cr[3] > 0 else 1.0
    scale_c4 = 0.5 * (sc_cb4 + sc_cr4)
    blend_c4 = max(0.0, min(1.0, 1.0 - 0.5 * (whw[1][4] + whw[2][4]) / 16.0))
    if is_tnr:
        scale_y4 = thresh[0][4] / (16.0 * (noise_y[3] * 0.5)) if noise_y[3] > 0 else 1.0
        blend_y4 = max(0.0, min(1.0, 1.0 - whw[0][4] / 16.0))
        struct.pack_into("<4f", row, 0xd0, scale_y4, blend_y4, scale_c4, blend_c4)
    else:
        struct.pack_into("<4f", row, 0xd0, scale_c4, blend_c4, 0.0, 0.0)
    return bytes(row)


def collect_sensor(core_sys, dcc, is_rear):
    run = make_autotuner(core_sys, dcc, is_rear)
    asf_rows, wnr_rows, tnr_rows = [], [], []
    for g0, g1, lux0, lux1, ag, dg in KNOTS:
        a = run(0x46d9bc, ag, dg)
        w = run(0x475664, ag, dg)
        t = run(0x46fd48, ag, dg)
        if (len(a), len(w), len(t)) != (0x9a4, 0x60, 0x78):
            raise ValueError('unexpected AutoTuner output size')
        asf_rows.append(asf_s6_to_row(a, g0, g1, lux0, lux1))
        wnr_rows.append(hw420_to_row(w, g0, g1, lux0, lux1, is_tnr=False))
        tnr_rows.append(hw420_to_row(t[0x18:], g0, g1, lux0, lux1, is_tnr=True))
    return asf_rows, wnr_rows, tnr_rows

def collect_sensor_windows_knots(core_sys, dcc, is_rear):
    run = make_autotuner(core_sys, dcc, is_rear)
    wnr_rows, tnr_rows = [], []
    for i, (g0, g1, gain) in enumerate(KNOTS_WINDOWS):
        lux0, lux1 = KNOTS[i][2], KNOTS[i][3]   # unused while the rows are gain triggered
        ag = min(gain, 8) * 256
        dg = gain * 65536 // ag
        w = run(0x475664, ag, dg)
        t = run(0x46fd48, ag, dg)
        if (len(w), len(t)) != (0x60, 0x78):
            raise ValueError('unexpected AutoTuner output size')
        wnr_rows.append(hw420_to_row(w, g0, g1, lux0, lux1, is_tnr=False))
        tnr_rows.append(hw420_to_row(t[0x18:], g0, g1, lux0, lux1, is_tnr=True))
    return wnr_rows, tnr_rows


def fmt_rows(name, rows, knots=KNOTS):
    nwords = len(rows[0]) // 4
    lines = [f"static const uint32_t {name}[6][{nwords}] = {{"]
    for i, r in enumerate(rows):
        words = struct.unpack(f"<{nwords}I", r)
        lines.append(f"    {{ /* row {i}: gain {knots[i][0]:.1f}x..{knots[i][1]:.1f}x */")
        for k in range(0, len(words), 8):
            chunk = ", ".join(f"0x{w:08x}u" for w in words[k:k + 8])
            lines.append(f"        {chunk},")
        lines.append("    },")
    lines.append("};")
    return "\n".join(lines)


def _render(rear_data, front_data):
    r_asf, r_wnr, r_tnr = rear_data
    f_asf, f_wnr, f_tnr = front_data
    parts = [
        "/* Auto-generated by N1/tests/gen_cpp_n1_data.py from Windows 10 Mobile",
        " * qccamcore8992.sys VFE_10100003 AutoTuner (Unicorn Path A):",
        " *   ASF_s6 @ 0x46d9bc, WNR_s6 @ 0x475664, TNR_s6 @ 0x46fd48",
        " *   Rear: 0AEACA05.dcc, Front: 0A214001.dcc.",
        " * Guarded by TALKMAN_CPP_FRONT so each .so embeds only its own sensor tables.",
        " */",
        "#ifndef TALKMAN_CPP_N1_DATA_H",
        "#define TALKMAN_CPP_N1_DATA_H",
        "#include <stdint.h>",
        "",
        "#if TALKMAN_CPP_FRONT",
        fmt_rows("n1_dyn_asf_rows", f_asf),
        "",
        fmt_rows("n1_dyn_wnr_rows", f_wnr),
        "",
        fmt_rows("n1_dyn_tnr_rows", f_tnr),
        "#else",
        fmt_rows("n1_dyn_asf_rows", r_asf),
        "",
        fmt_rows("n1_dyn_wnr_rows", r_wnr),
        "",
        fmt_rows("n1_dyn_tnr_rows", r_tnr),
        "#endif",
        "",
        "#endif /* TALKMAN_CPP_N1_DATA_H */",
        "",
    ]
    return "\n".join(parts)


def cpp_n1_data_h(core_sys, rear_dcc, front_dcc):
    rear = collect_sensor(core_sys, rear_dcc, True)
    front = collect_sensor(core_sys, front_dcc, False)
    return _render(rear, front).encode('ascii')


def cpp_n1_knots_data_h(core_sys, rear_dcc, front_dcc):
    r_wnr, r_tnr = collect_sensor_windows_knots(core_sys, rear_dcc, True)
    f_wnr, f_tnr = collect_sensor_windows_knots(core_sys, front_dcc, False)

    def block(wnr, tnr):
        return [fmt_rows("n1k_dyn_wnr_rows", wnr, KNOTS_WINDOWS), "",
                fmt_rows("n1k_dyn_tnr_rows", tnr, KNOTS_WINDOWS)]

    return "\n".join([
        "/* Generated by extract/wingen.py (cpp_n1_knots_data_h) from your own Windows files:",
        " * qccamcore8992.sys WNR_s6 @ 0x475664, TNR_s6 @ 0x46fd48; rear 0AEACA05.dcc,",
        " * front 0A214001.dcc. Rows for persist.vendor.camera.talkman.re16.cppknots=1. */",
        "#ifndef TALKMAN_CPP_N1_KNOTS_DATA_H",
        "#define TALKMAN_CPP_N1_KNOTS_DATA_H",
        "#include <stdint.h>",
        "",
        "#if TALKMAN_CPP_FRONT",
        *block(f_wnr, f_tnr),
        "#else",
        *block(r_wnr, r_tnr),
        "#endif",
        "",
        "#endif /* TALKMAN_CPP_N1_KNOTS_DATA_H */",
        "",
    ]).encode('ascii')


def isp_demosaic_data_h(core_sys, rear_dcc):
    d, _hw, blocks = _emulator(core_sys, rear_dcc)
    for blk in blocks:
        if d.r32(blk + 4) != 0x1030000E:
            continue
        vt = d.r32(blk)
        sh = d.alloc(0x140)
        d.call(d.r32(vt + 12) & ~1, blk, sh)
        bufs = []
        for k in range(d.r32(sh)):
            buf = d.alloc(max(d.r32(sh + 16 + k * 12), 16))
            d.w32(sh + 0x80 + k * 4, buf)
            bufs.append(buf)
        d.call(d.r32(vt + 16) & ~1, blk, sh, budget=5_000_000)
        words = struct.unpack('<94I', d.u.mem_read(bufs[0], 376))
        out = ['/* Generated by extract/wingen.py (isp_demosaic_data_h) from your own Windows files:',
               ' * qccamcore8992.sys Demosaic_s4 @ 0x46dd90, 376-byte demosaic3 block. */',
               'static const uint32_t win_demosaic3[94] = {']
        for i in range(0, 94, 8):
            out.append('    ' + ', '.join('0x%08xu' % w for w in words[i:i + 8]) + ',')
        out.append('};')
        return ('\n'.join(out) + '\n').encode('ascii')
    raise ValueError('demosaic block not found')


def yboost_curve_h(icaros_dll):
    """First 68 entries of the LUT that Icaros.dll 0x1013c0cc builds (identity above that)."""
    import lcmgen  # noqa: F401  (adds extract/.pylib to the module path)
    import unicorn
    from unicorn import arm_const as A

    image = winfw.pe_map(icaros_dll, 'full')
    pe = struct.unpack_from('<I', image, 0x3c)[0]
    if struct.unpack_from('<I', image, pe + 24 + 28)[0] != 0x10000000:
        raise ValueError('not the expected Icaros.dll')
    heap, stack, stub = 0x20000000, 0x30000000, 0x40000000
    u = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_THUMB)
    u.ctl_set_cpu_model(A.UC_CPU_ARM_CORTEX_A15)
    u.mem_map(0x10000000, (len(image) + 4095) & ~4095)
    u.mem_write(0x10000000, image)
    for base in (heap, stack, stub):
        u.mem_map(base, 0x100000)
    u.reg_write(A.UC_ARM_REG_C1_C0_2, 0xf00000)
    u.reg_write(A.UC_ARM_REG_FPEXC, 0x40000000)
    top = [heap]

    def alloc(n):
        p = top[0]
        top[0] = (p + n + 15) & ~15
        return p

    def hook(_u, address, _size, _x):
        if address == stub:                       # operator new
            u.reg_write(A.UC_ARM_REG_R0, alloc(u.reg_read(A.UC_ARM_REG_R0)))
        if address in (stub + 16, 0x10036108, 0x10036120):   # delete, stack cookies
            u.reg_write(A.UC_ARM_REG_PC, u.reg_read(A.UC_ARM_REG_LR))

    u.mem_write(stub, b'\x70\x47' * 16)            # bx lr
    for slot, target in ((0x102460e0, stub), (0x10246010, stub + 16)):
        u.mem_write(slot, struct.pack('<I', target | 1))
    for address in (stub, stub + 16, 0x10036108, 0x10036120):
        u.hook_add(unicorn.UC_HOOK_CODE, hook, begin=address, end=address)
    obj, lut = alloc(0x200), alloc(1024)
    for offset, value in ((32, 8), (0x134, lut), (0x13c, 255), (0x140, 0xbe84816f), (0x144, 0xbeaf1aa0),
                          (0x148, 0xbf51b717), (0x14c, 0xbf5db22d), (0x130, 0x3f4ccccd)):
        u.mem_write(obj + offset, struct.pack('<I', value))
    u.reg_write(A.UC_ARM_REG_SP, stack + 0xff000)
    u.reg_write(A.UC_ARM_REG_LR, (stub + 32) | 1)
    u.reg_write(A.UC_ARM_REG_R0, obj)
    u.reg_write(A.UC_ARM_REG_R1, 8)
    u.emu_start(0x1013c0cc | 1, stub + 32, count=10_000_000)
    curve = struct.unpack('<256I', u.mem_read(lut, 1024))
    if u.reg_read(A.UC_ARM_REG_R0) or list(curve[68:]) != list(range(68, 256)) or max(curve) > 255:
        raise ValueError('unexpected saturation curve')
    out = ['/* Generated by extract/wingen.py (yboost_curve_h) from your own Windows Icaros.dll',
           ' * (LUT built by 0x1013c0cc, entries 0..67). */',
           'static const uint8_t curve[] = {']
    for i in range(0, 68, 24):
        out.append('    ' + ','.join(str(b) for b in curve[i:min(i + 24, 68)]) + ',')
    out.append('};')
    return ('\n'.join(out) + '\n').encode('ascii')
