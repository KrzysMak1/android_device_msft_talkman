#!/usr/bin/env python3
"""re16.antiband through the real original_aec_engine.h and the original Windows solver (see armhost.py).

  TALKMAN_CAMERA_ETC=<dir with the extracted Windows files> python3 -I antiband_unicorn.py [workdir]

Closed loop: a uniform scene of a given level, brightness = level * exposure * gain of the previous
reply. Synthetic NVM and statistics: the numbers are not those of a real phone.
"""
import pathlib, struct, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from armhost import HEAP, Host
from unicorn import UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_PC

PROP = 'persist.vendor.camera.talkman.re16.antiband'
PERIOD = {'50': 10000, '60': 1000000 / 120}
STILL = {0: ('persist.vendor.camera.talkman.re16.arcstill', '1', 66000),
         1: ('persist.vendor.camera.talkman.re16.frontstill', '1', 133000)}
LEVELS = (200, 60, 40, 20, 8, 2)
failures = []


def check(ok, what):
    if not ok:
        failures.append(what)
        print('FAIL', what)


class Cam:
    def __init__(self, front, workdir, max_total_q8=None):
        self.h = h = Host(front, workdir=workdir)
        self.front, self.seq = front, 0
        ll, vt, fll = (2750, 99840000, 2084) if front else (6024, 600000000, 4150)
        margin = ((9 if front else 20) * ll * 1000000 + vt - 1) // vt
        min_q8, max_q8 = 15 * 256, vt * 256 // (ll * fll)
        ma = 4096 if front else 2048
        mt = max_total_q8 or (4096 if front else 32456)
        self.mt = mt
        self.limits = struct.pack('<12I', 1, front, ll, vt, fll, min_q8, max(max_q8, min_q8),
                                  (ll * 1000000 + vt - 1) // vt, 256000000 // min_q8 - margin, min(ma, mt),
                                  max(256, mt * 256 // ma), mt)
        self.p = h.alloc(48)
        h.u.mem_write(self.p, self.limits)
        self.state = (10000, 256, 256)

    def frame(self, level, locked=0, still=0):
        us, ag, dg = self.state
        g = us / 10000 * ag / 256 * dg / 256
        self.seq += 1
        status = self.h.call('drv_frame', self.p, self.seq, int(min(1023, level * g) + .5), us, ag, dg, locked, still)
        assert status == 0, status
        ae = self.h.rd(self.h.syms['reply_out'], 280)[32:148]
        out = dict(us=struct.unpack_from('<I', ae, 0)[0], ag=struct.unpack_from('<H', ae, 0x12)[0],
                   dg=struct.unpack_from('<I', ae, 0x1c)[0], iso=struct.unpack_from('<I', ae, 0x44)[0])
        out['total_q8'] = out['ag'] * out['dg'] / 256
        out['product'] = out['us'] * out['total_q8'] / 256
        if not still:
            self.state = (out['us'], out['ag'], out['dg'])
        return out

    def settle(self, level, n=14, **kw):
        for _ in range(n):
            out = self.frame(level, **kw)
        return out

    def settings_word(self):
        s = self.h.call('drv_settings')
        return self.h.r32(s + 0x14), self.h.rd(s + 0xa8, 1)[0]


def on_grid(us, hz):
    """0x4b3ff4 rounds only times between one and four mains half periods."""
    period = PERIOD[hz]
    if us > 4.005 * period:
        return True
    return us >= period * 0.995 and abs(us / period - round(us / period)) * period <= 2.0


def run(front, workdir):
    name = 'front' if front else 'rear'
    table = {}
    for hz in (None, '50', '60'):
        for level in LEVELS:
            cam = Cam(front, workdir)
            cam.h.props[PROP] = hz or '0'
            table[hz, level] = out = cam.settle(level)
            word, inhibit = cam.settings_word()
            if hz:
                check(word == {'50': 1, '60': 2}[hz] and inhibit == 0, f'{name} {hz} settings {word} {inhibit}')
                if out['us'] >= PERIOD[hz]:
                    check(on_grid(out['us'], hz), f'{name} {hz} Hz level {level}: {out["us"]} us off the grid')
            else:
                check(word == 0 and inhibit == 1, f'{name} off: settings {word} {inhibit}')
            check(out['total_q8'] <= cam.mt + 1, f'{name} {hz} total gain over bound')
        for level in LEVELS:
            if hz:
                a, b = table[None, level]['product'], table[hz, level]['product']
                check(abs(b / a - 1) <= 0.02, f'{name} {hz} level {level}: exposure product {a:.0f} -> {b:.0f}')
    print(f'{name}: level | off | 50 Hz | 60 Hz   (time us, total gain x, ISO)')
    for level in LEVELS:
        print(f'  {level:4} | ' + ' | '.join(
            f'{table[h, level]["us"]:6} x{table[h, level]["total_q8"] / 256:6.2f} {table[h, level]["iso"]:5}'
            for h in (None, '50', '60')))

    # Property changed during a stream, "0" restores the frequency word, AE lock keeps the result.
    cam = Cam(front, workdir)
    for value in ('', '50', '60', '0', '50'):
        cam.h.props[PROP] = value
        out = cam.settle(20)
        word, inhibit = cam.settings_word()
        check((word, inhibit) == {'': (1, 0), '0': (0, 1), '50': (1, 0), '60': (2, 0)}[value],
              f'{name} toggle to {value!r}: {word} {inhibit}')
        if value in ('50', '60'):
            check(on_grid(out['us'], value), f'{name} toggle to {value}: {out["us"]}')
    for network, sim, expected in (('26003', '', 1), ('310260', '26003', 2), ('', '44010', 1), ('', '45005', 2)):
        cam.h.props.update({PROP: '', 'gsm.operator.numeric': network, 'gsm.sim.operator.numeric': sim})
        cam.settle(20)
        check(cam.settings_word() == (expected, 0), f'{name} country {network!r}/{sim!r}: {cam.settings_word()}')
    cam.h.props[PROP] = '50'
    held = cam.settle(20)
    locked = cam.frame(200, locked=1)
    check((locked['us'], locked['ag'], locked['dg']) == (held['us'], held['ag'], held['dg']),
          f'{name} AE lock moved {held} -> {locked}')
    cam.h.props[PROP] = '60'
    locked = cam.frame(200, locked=1)
    check(locked['us'] == held['us'], f'{name} property change applied while locked')
    out = cam.settle(20)
    check(on_grid(out['us'], '60'), f'{name} after unlock: {out["us"]}')

    # Still solver (stage 5): a separate engine context, as talkman-stock-awbd keeps it.
    prop, value, limit = STILL[front]
    print(f'{name} still (cap {limit} us): level | off | 50 Hz | 60 Hz')
    for level in (8, 2, 0.5):
        row = {}
        for hz in ('0', '50', '60'):
            cam = Cam(front, workdir)
            cam.h.props.update({prop: value, PROP: hz})
            row[hz] = out = cam.frame(level, still=limit)
            check(out['us'] <= limit and out['total_q8'] <= cam.mt + 1, f'{name} still {hz} over cap {out}')
            if hz != '0' and out['us'] >= PERIOD[hz] and out['us'] < limit:
                check(on_grid(out['us'], hz), f'{name} still {hz} level {level}: {out["us"]}')
        for hz in ('50', '60'):
            check(abs(row[hz]['product'] / row['0']['product'] - 1) <= 0.02, f'{name} still {hz} product {level}')
        print(f'  {level:4} | ' + ' | '.join(f'{r["us"]:6} x{r["total_q8"] / 256:6.2f}' for r in row.values()))

    # The ISO bound (0x48e490) keeps working: total gain limited to the analog range
    # (8x rear; the engine accepts no lower limit) in a very dark scene.
    bound = 4096 if front else 2048
    for hz in ('0', '50', '60'):
        cam = Cam(front, workdir, max_total_q8=bound)
        cam.h.props[PROP] = hz
        out = cam.settle(0.5)
        check(out['total_q8'] <= bound + 1, f'{name} {hz} ignores the gain bound: {out}')
        print(f'{name} bound {bound // 256}x, {hz:>2}: {out["us"]} us x{out["total_q8"] / 256:.2f} ISO {out["iso"]}')

    # Which instructions read the two settings fields in one AE frame.
    cam = Cam(front, workdir)
    cam.h.props[PROP] = '50'
    seen = {'base': 0, 0x14: set(), 0xa8: set()}

    def read(uc, access, address, size, value, data):
        off = address - seen['base']
        if off in (0x14, 0xa8):
            seen[off].add(uc.reg_read(UC_ARM_REG_PC))
    # Installed before the first emulated instruction touches the heap.
    cam.h.u.hook_add(UC_HOOK_MEM_READ, read, begin=HEAP, end=HEAP + 0x4000000)
    cam.frame(20)
    seen['base'] = cam.h.call('drv_settings')
    cam.frame(20)
    check(seen[0x14] and seen[0xa8], f'{name} no reader of the settings fields seen')
    print(f'{name} readers of settings+0x14 {sorted(map(hex, seen[0x14]))}, +0xa8 {sorted(map(hex, seen[0xa8]))}')

if __name__ == '__main__':
    work = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix='tkaec-')
    # optional second argument: rear or front, so that both can run at the same time
    for front in {'rear': (0,), 'front': (1,)}.get(sys.argv[2] if len(sys.argv) > 2 else '', (0, 1)):
        run(front, work)
    print('FAILURES', len(failures))
    sys.exit(1 if failures else 0)
