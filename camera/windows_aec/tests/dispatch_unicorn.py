"""Exercise the actual ARM32 dispatcher against the supplied Icaros gate cases."""
import struct
import tempfile
import subprocess
from pathlib import Path
import armhost
from armhost import Host, UC_HOOK_CODE, UC_ARM_REG_SP

class Android(Host):
    # This checkout uses Bionic ARM32 headers in place of armstubs.
    def f_fstat(self, fd, st, *_):
        self.u.mem_write(st+16, struct.pack('<I', 0o100600))
        self.u.mem_write(st+48, struct.pack('<Q', len(self.handles[fd][0])))
        return 0

def baseline(front, tmp, packed):
    # Compile the pre-change driver and headers, sharing unchanged includes.
    here = armhost.HERE
    old = Path(tmp)/'old'
    ae = old/'windows_aec'
    (ae/'tests').mkdir(parents=True)
    for name in ['windows_lsc','windows_awb','windows_gamma','sensors','talkman_frameboard.h']:
        (old/name).symlink_to(here.parent.parent/name)
    for path in here.parent.glob('*.h'):
        if path.name in ['aec_protocol.h','touch_roi.h','original_aec_engine.h']:
            (ae/path.name).write_bytes(subprocess.check_output(
                ['git','show','HEAD:camera/windows_aec/'+path.name],cwd=here))
        else:
            (ae/path.name).symlink_to(path)
    # Resolve the protocol locally before an unchanged symlinked dependency
    # can include the workspace version via its own relative path.
    (ae/'tests/engine_driver.c').write_bytes(b'#include "../aec_protocol.h"\n' + subprocess.check_output(
        ['git','show','HEAD:camera/windows_aec/tests/engine_driver.c'],cwd=here))
    with (ae/'tests/engine_driver.c').open('a') as driver:
        driver.write('''
_Static_assert(TALKMAN_AEC_VERSION==1 && TALKMAN_AEC_FACE_VERSION==2 &&
               TALKMAN_AEC_TOUCH_VERSION==3, "HEAD protocol");
int peer(unsigned version) {
    request.version=version;
    return original_aec_frame(&engine,&request,&reply_out,0,0,0);
}
''')
    armhost.HERE = ae/'tests'
    try:
        old_host = Android(front, {}, str(old))
    finally:
        armhost.HERE = here
    l = old_host.alloc(48)
    old_host.u.mem_write(l,packed)
    for seq, locked in [(1,0),(2,1)]:
        assert old_host.call('drv_frame',l,seq,80,10000,256,256,locked,0) == 0
        if seq == 1:
            for version in (4,5,6):
                status = old_host.call('peer',version)
                assert status == 1,(version,status)
        yield old_host.rd(old_host.syms['reply_out'],280)

def run(front, tmp):
    h = Android(front, {}, tmp)
    limits = h.alloc(48)
    timing = (2750,99840000,1211) if front else (6024,600000000,3320)
    h.u.mem_write(limits, struct.pack('<12I',1,front,*timing,7680,7680,28 if front else 11,
                                      33000,4096 if front else 2048,511 if front else 4057,
                                      8176 if front else 32456))
    calls = []
    def hook(u, addr, size, arg):
        if addr == 0x4977b8:
            calls.append('wb')
        elif addr == 0x4891b0:
            control = h.r32(u.reg_read(UC_ARM_REG_SP))
            calls.append((h.r32(control+4),h.rd(control+14,1)[0]))
        else:
            calls.append(h.r32(u.reg_read(UC_ARM_REG_SP)+0x90))
    for addr in [0x4977b8,0x4891b0,0x4892d0]:
        h.u.hook_add(UC_HOOK_CODE,hook,begin=addr,end=addr)
    seq = 0
    def frame(flags, level, still=0):
        nonlocal seq
        seq += 1
        calls.clear()
        rc = h.call('drv_frame',limits,seq,level,10000,256,256,flags,still)
        assert rc == int(bool(still)), (rc,flags,seq)
        return h.r32(h.syms['reply_out']+32)
    old = baseline(front,tmp,h.rd(limits,48))
    frame(0,80)
    assert h.rd(h.syms['reply_out'],280) == next(old)
    assert calls == ['wb',(0,0),0],calls
    frame(1,80)
    assert h.rd(h.syms['reply_out'],280) == next(old)
    assert calls == ['wb'],calls
    for video in (0,1,0):
        times, gains = [], []
        mode, branch = (5,2) if video else (0,0)
        for ae,wb,level in [(0,0,120),(1,0,10),(0,1,8),(1,1,220),(0,0,225),(0,0,45)]:
            times.append(frame(2+ae+wb*4+video*8,level))
            gains.append(struct.unpack('<H',h.rd(h.syms['reply_out']+32+0x12,2))[0])
            cfg = h.call('drv_config')
            assert h.r32(cfg+60) == mode
            assert h.rd(cfg+0x36,1)[0] == wb
            expected = ([] if wb else ['wb']) + [(mode,ae),branch]
            assert calls == expected,(seq,calls,expected)
            current = h.rd(h.syms['reply_out']+32+116,112)
            if wb:
                assert current == previous and not h.rd(cfg+0xa5,1)[0]
            previous = current
        print('profile',front,'mode/branch',mode,branch,'worker us',times,'AG Q8',gains)
        if video:
            frame(10,40,133000)
            assert not calls
    print('PASS HEAD reply bytes, old engine rejects new versions, legacy lock bypass, independent locks, retained WB, unlock, video snapshot refusal')

for front in (0,1):
    with tempfile.TemporaryDirectory(dir='/tmp') as tmp:
        run(front,tmp)
