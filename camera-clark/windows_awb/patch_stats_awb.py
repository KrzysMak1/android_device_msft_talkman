"""Pinned AWB init/deinit hooks in EXISTING RX padding. No address relocation.
Preserve every existing load/PLT/GOT address, ARM unwind table, dependency and
all original AF entrypoints. Only extend first RX mapping into verified zero
file padding before the next segment. No new writable/executable mapping.
"""
import argparse,hashlib,json,pathlib,struct,subprocess,sys,tempfile
from pinned_elf32 import ELFFile
P=pathlib.Path(__file__).resolve().parent;R=P.parents[4]
ap=argparse.ArgumentParser();ap.add_argument('source',type=pathlib.Path);ap.add_argument('destination',type=pathlib.Path);ap.add_argument('--clang',type=pathlib.Path,default=R/'prebuilts/clang/host/linux-x86/clang-r383902b1/bin/clang');ap.add_argument('--helper-path',default='/vendor/lib/libtalkman_windows_awb.so');args=ap.parse_args()
assert args.helper_path.startswith('/')and not any(c in args.helper_path for c in ['"','\\','\n','\r'])
raw=bytearray(args.source.read_bytes());source_sha=hashlib.sha256(raw).hexdigest()
if source_sha=='ae3b79054459c96c5826acd84cb122d0091c8d7dad22d46833746511efb2bdc3'and args.helper_path=='/vendor/lib/libtalkman_windows_awb.so':
 if args.source!=args.destination:args.destination.parent.mkdir(parents=True,exist_ok=True);args.destination.write_bytes(raw)
 print('Verified already-patched AWB hooks:',source_sha);sys.exit(0)
assert source_sha=='909282cbcc2b6565859bf10eff7f839f318c0f3b589d05d675976241f7860cc1',source_sha
with args.source.open('rb')as f:
 e=ELFFile(f);assert e.elfclass==32 and e['e_machine']=='EM_ARM'
 phoff=e['e_phoff'];phsize=e['e_phentsize'];segments=list(e.iter_segments());loads=[s for s in segments if s['p_type']=='PT_LOAD'];rx=loads[0];rw=loads[1]
 assert rx['p_vaddr']==0 and rx['p_offset']==0 and rx['p_flags']==5 and rw['p_flags']==6
 start=(rx['p_filesz']+3)&~3;capacity=rw['p_offset']-start
 assert capacity>=512 and not any(raw[start:rw['p_offset']])
 assert(start+capacity+4095)&~4095<=rw['p_vaddr']&~4095
 dyn=e.get_section_by_name('.dynsym');got={}
 for rel in e.get_section_by_name('.rel.plt').iter_relocations():got[dyn.get_symbol(rel['r_info_sym']).name]=rel['r_offset']
 assert all(n in got for n in ['dlopen','dlsym','dlclose'])
 assert next(s for s in dyn.iter_symbols()if s.name=='awb_port_init')['st_value']==0x1524d
 assert next(s for s in dyn.iter_symbols()if s.name=='awb_port_deinit')['st_value']==0x15219
 init_prefix=bytes(raw[0x1524c:0x15254]);done_prefix=bytes(raw[0x15218:0x1521c])
 assert init_prefix.hex()=='404b2de9f04387b0'and done_prefix.hex()=='10b50446',(init_prefix.hex(),done_prefix.hex())
 initial_literal=struct.unpack_from('<I',raw,0x15350)[0]
asm=['.syntax unified','.thumb','.text','.p2align 2']
for i,name in enumerate(['talkman_awb_port_init','talkman_awb_port_done']):
 asm += [f'.global hook_{i}',f'hook_{i}:','push.w {r0-r8,lr}','adr.w r0, library_name','movw r1, #4098',f'ldr r3, open_delta_{i}',f'.global add_open_{i}',f'add_open_{i}:','add r3, pc','ldr r3, [r3]','blx r3',f'cbz r0, fallback_{i}','mov r4, r0',f'adr.w r1, symbol_{i}',f'ldr r3, sym_delta_{i}',f'.global add_sym_{i}',f'add_sym_{i}:','add r3, pc','ldr r3, [r3]','blx r3','mov r5, r0',f'cbz r5, close_fallback_{i}','ldr r0, [sp]','ldr r1, [sp,#4]',f'adr.w r2, original_{i}','adds r2,#1','blx r5','mov r6,r0',f'b close_{i}',f'close_fallback_{i}:','movs r6,#0',f'close_{i}:','mov r0,r4',f'ldr r3, close_delta_{i}',f'.global add_close_{i}',f'add_close_{i}:','add r3, pc','ldr r3, [r3]','blx r3',f'cbz r5, fallback_{i}','str r6,[sp]','pop.w {r0-r8,pc}',f'fallback_{i}:','ldr r0,[sp]','ldr r1,[sp,#4]',f'adr.w r3, original_{i}','adds r3,#1','blx r3','str r0,[sp]','pop.w {r0-r8,pc}','.p2align 2']
 for n in ['open','sym','close']:asm += [f'.global {n}_delta_{i}',f'{n}_delta_{i}: .word 0']
 asm += [f'.global original_{i}',f'original_{i}:']
 if not i:asm+=['ldr r3, initial_literal','.byte '+','.join(hex(x)for x in init_prefix[2:])]
 else:asm+=['.byte '+','.join(hex(x)for x in done_prefix)]
 asm += [f'.global return_{i}',f'return_{i}: b.w return_{i}','.p2align 2']
asm+=['initial_literal: .word '+hex(initial_literal),'library_name: .asciz "'+args.helper_path+'"','symbol_0: .asciz "talkman_awb_port_init"','symbol_1: .asciz "talkman_awb_port_done"','.p2align 2']
args.destination.parent.mkdir(parents=True,exist_ok=True);temporary=tempfile.TemporaryDirectory(prefix='talkman-awb-hook-');src=pathlib.Path(temporary.name)/'awb-trampolines.S';obj=src.with_suffix('.o');src.write_text('\n'.join(asm)+'\n')
subprocess.run([str(args.clang),'--target=armv7a-linux-androideabi30','-mthumb','-mcpu=cortex-a53','-c',str(src),'-o',str(obj)],check=True)
with obj.open('rb')as f:
 e=ELFFile(f);code=bytearray(e.get_section_by_name('.text').data());symbols={s.name:s['st_value']&~1 for s in e.get_section_by_name('.symtab').iter_symbols()}
assert len(code)<=capacity,(len(code),capacity)
def branch(source,target):
 delta=target-source-4;assert delta%2==0 and-(1<<24)<=delta<(1<<24);delta&=(1<<25)-1;s=delta>>24;i1=(delta>>23)&1;i2=(delta>>22)&1
 return struct.pack('<HH',0xf000|(s<<10)|((delta>>12)&1023),0x9000|((1^i1^s)<<13)|((1^i2^s)<<11)|((delta>>1)&2047))
for i,entry in enumerate([0x1524c,0x15218]):
 for name,func in [('open','dlopen'),('sym','dlsym'),('close','dlclose')]:
  at=symbols[f'{name}_delta_{i}'];origin=start+symbols[f'add_{name}_{i}']+4;struct.pack_into('<I',code,at,(got[func]-origin)&0xffffffff)
 at=symbols[f'return_{i}'];code[at:at+4]=branch(start+at,entry+(8 if i==0 else 4))
 raw[entry:entry+4]=branch(entry,start+symbols[f'hook_{i}'])
 if not i:raw[entry+4:entry+8]=b'\x00\xbf'*2
raw[start:start+len(code)]=code
index=next(i for i,s in enumerate(segments)if s is rx or(s['p_type']=='PT_LOAD'and s['p_vaddr']==0))
end=start+len(code);struct.pack_into('<II',raw,phoff+index*phsize+16,end,end)
if args.helper_path=='/vendor/lib/libtalkman_windows_awb.so':assert hashlib.sha256(raw).hexdigest()=='ae3b79054459c96c5826acd84cb122d0091c8d7dad22d46833746511efb2bdc3'
staged=args.destination.with_name(args.destination.name+'.awb-new');staged.write_bytes(raw);staged.replace(args.destination)
report=dict(status='PASS',source_sha256=source_sha,patched_sha256=hashlib.sha256(raw).hexdigest(),rx_padding_start=hex(start),code_bytes=len(code),available_bytes=capacity,all_original_addresses_preserved=True,AF_event_address='0x220d1',new_writable_executable_mappings=False,note_unwind_dependencies_unchanged=True,installed=False)
(args.destination.parent/'stats-awb-patch.json').write_text(json.dumps(report,indent=2)+'\n');print(report)
