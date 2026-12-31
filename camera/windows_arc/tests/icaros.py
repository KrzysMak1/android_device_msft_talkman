"""Compare DNG directory and operation fields to the actual Icaros builders."""
from narzedzia.probe import (Arm, UC_HOOK_CODE, UC_ARM_REG_R0, UC_ARM_REG_SP,
                             UC_ARM_REG_PC, UC_ARM_REG_LR)
from pathlib import Path
import struct
import sys

data = Path(sys.argv[1]).read_bytes()
a = Arm('ic')
tags = {}
def collect(u, addr, size, arg):
    tag = u.reg_read(UC_ARM_REG_R0+1)
    tags[tag] = a.r(u.reg_read(UC_ARM_REG_SP))[0]
    u.reg_write(UC_ARM_REG_R0,0)
    u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
a.u.hook_add(UC_HOOK_CODE,collect,begin=0x101c0978,end=0x101c0978)

def ifd(at):
    n = struct.unpack_from('<H',data,at)[0]
    return {i:(count,value) for i,t,count,value in
            struct.iter_unpack('<HHII',data[at+2:at+2+12*n])}

root = ifd(8)
raw = ifd(root[330][1])
a.call(0x101ad2de,stop=0x101ad30a)
assert [tags[k] for k in (262,277)] == [root[k][1] for k in (262,277)] == [2,3]
a.call(0x101add94, a.alloc(128),regs={10:1},stop=0x101addca)
assert [tags[k] for k in (262,277)] == [raw[k][1] for k in (262,277)] == [32803,1]
n,pos = raw[51009]
p = a.alloc(4096)
assert a.call(0x101bfa08,p,5344,3744,17,13,2) == n == 3908
assert a.r(p)[0] == 0x04000000
for c in range(4):
    q = pos+4+c*976
    area = p+72+72*c
    assert data[q:q+16] == a.u.mem_read(p+4+16*c,16)
    assert data[q+16:q+56] == a.u.mem_read(area,40)
    assert data[q+72:q+88] == a.u.mem_read(area+56,16)
    assert data[q+88:q+92] == a.u.mem_read(p+360,4)
    assert struct.unpack('>dd',a.u.mem_read(area+40,16)) == (1/13,1/17)
print('PASS Icaros RGB/CFA 262,277 and four opcode headers/areas. Spacing differs for Camera2 endpoints')
