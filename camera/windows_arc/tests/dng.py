"""Run the unchanged main of each writer with synthetic RAW and calibration."""
from pathlib import Path
import os, shutil, struct, subprocess, sys
from armhost import synthetic_nvm, ETC

tmp = Path(sys.argv[1])
packet, output = tmp/'packet', tmp/'frame0-output0.bin'
cal = tmp/'synthetic.bin'
cal.write_bytes(synthetic_nvm(False))
mesh = tmp/'mesh'
ts = 120000000001
w = 5344
prop = 'persist.vendor.camera.talkman.re16.'
values = [1 + (i*4+c)/1024 for i in range(221) for c in range(4)]

def render(exe, **switches):
    env = dict(os.environ, **{prop+k:str(v) for k,v in switches.items()})
    with mesh.open('rb') as fd:
        env['TALKMAN_DNG_MAP_FD'] = str(fd.fileno())
        subprocess.run([tmp/exe, '-', '-', ETC/'windows-rear.dcc', cal, tmp, '-', packet],
                       env=env, pass_fds=(fd.fileno(),), check=True)
    data = output.read_bytes()
    output.unlink()
    return data

def directory(data, offset):
    n, = struct.unpack_from('<H', data, offset)
    entries = [struct.unpack_from('<HHII', data, offset+2+i*12) for i in range(n)]
    assert [i[0] for i in entries] == sorted(set(i[0] for i in entries))
    assert struct.unpack_from('<I',data,offset+2+n*12)[0] == 0
    return {i:(t,c,v) for i,t,c,v in entries}

def check(data, preview, shading, shot):
    root = directory(data,8)
    assert (330 in root) == preview
    raw = directory(data,root[330][2]) if preview else root
    assert raw[262][2] == 32803 and raw[277][2] == 1
    assert raw[256][2] == w and raw[257][2] == h and raw[279][2] == len(plane)
    at = raw[273][2]
    assert data[at:at+len(plane)] == plane
    assert (34665 in root) == shot and (50720 in raw) == shot
    assert (51009 in raw) == shading
    if shading:
        assert root[50707][2] == 0x301
        kind,length,start = raw[51009]
        assert (kind,length,start+length) == (7,3908,at)
        assert struct.unpack_from('>I',data,start) == (4,)
        for c in range(4):
            pos = start+4+976*c
            assert struct.unpack_from('>14I4dI',data,pos) == (
                9,0x01030000,0,960,c//2,c%2,h,w,0,1,2,2,13,17,1/12,1/16,0,0,1)
            assert list(struct.unpack_from('>221f',data,pos+92)) == values[c::4]
    if preview:
        assert (root[254][2],root[262][2],root[277][2]) == (1,2,3)
        assert struct.unpack_from('<3H',data,root[258][2]) == (8,8,8)
        assert (root[256][2],root[257][2]) == (334,h//16)
        p = root[273][2]
        assert p == at+len(plane) and p+root[279][2] == len(data)
        assert data[p] > data[p+1] > data[p+2] > 0
        assert data[p:p+3] != data[-3:]
    else:
        assert len(data) == at+len(plane)

for h in (3744,3008):
    stride = 2*w+32
    with packet.open('wb') as f:
        f.write(struct.pack('<10IQII',0x5741524c,2,w,h,stride,10,2,10000,100,
                            h*stride,ts,256,256))
        plane = bytearray()
        for y in range(h):
            a,b = (300,96) if y&1 else (500,260)
            row = struct.pack('<HH',a+y//32,b+y//64)*(w//2)
            f.write(row+b'\xff'*32)
            plane.extend(row)
    good = struct.pack('<Q884fII',ts,*values,0,0)
    mesh.write_bytes(good)
    old = render('old')
    assert old == render('writer') == render('writer',dngpreview='01',dngshading=0)
    check(old,False,False,False)
    for shot in (0,1):
        opts = dict(dngcapture=shot,dngwin=shot)
        if shot:
            assert render('old',**opts) == render('writer',**opts)
        for preview,shading in [(1,0),(0,1),(1,1)]:
            data = render('writer', dngpreview=preview,dngshading=shading,**opts)
            check(data,preview,shading and h==3744,shot)
            if preview and shading and shot:
                path = tmp/f'test-{h}.dng'
                path.write_bytes(data)
                tags = subprocess.check_output(['exiv2','-pa',path],text=True)
                assert 'SubIFD' in tags and 'CFA' in tags and 'ExposureTime' in tags
                reader = shutil.which('dcraw')
                if reader:
                    subprocess.run([reader,'-i','-v',path],check=True)
                    subprocess.run([reader,'-D','-4','-c',path],stdout=subprocess.DEVNULL,check=True)
                subprocess.run(['dcraw_emu','-h','-4','-Z',str(tmp/'decode.ppm'),path],check=True)
                assert (tmp/'decode.ppm').stat().st_size > w*h
                (tmp/'decode.ppm').unlink()
    if h==3744:
        for bad in (good[:-1],bytes(8)+good[8:],struct.pack('<Q',ts+1)+good[8:],
                    good[:-8]+struct.pack('<II',1,0),good[:8]+struct.pack('<f',float('nan'))+good[12:]):
            mesh.write_bytes(bad)
            assert render('writer',dngshading=1) == old
    print('PASS',w,h,'baseline bytes, padded RAW, RGB, capture, GainMaps/fallback, exiv2, dcraw_emu')
print('dcraw executable:',shutil.which('dcraw'))
