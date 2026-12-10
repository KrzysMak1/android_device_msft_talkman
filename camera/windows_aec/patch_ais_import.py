"""Rename a pinned undefined import only. No code, symbol-index or layout edits.
The undefined symbol64 precedes GNU hash symoffset70, so its name is not hashed.
All defined/exported names, GNU hash, relocations and AF addresses stay exact.
"""
import pathlib,hashlib,struct,sys,json
OLD='f02935f2be480fa39fbc05c0ee957246297bcebcce7dc34725e2b1f7630e2ad3'
CALLBACK_ROUTED='f32263a1eefae6c17f96bf027438549213c773dd8af40490f5faf796fa468db8'

def patch(data):
 sha=hashlib.sha256(data).hexdigest();raw=bytearray(data);h=struct.unpack_from('<16sHHIIIIIHHHHHH',raw);assert h[0][:5]==b'\x7fELF\x01'and h[2]==40
 ss=[struct.unpack_from('<10I',raw,h[6]+i*h[11])for i in range(h[12])];st=ss[h[13]];names=raw[st[4]:st[4]+st[5]];secs={bytes(names[s[0]:]).split(b'\0',1)[0].decode():s for s in ss}
 sy=secs['.dynsym'];ds=secs['.dynstr'];syms=[struct.unpack_from('<IIIBBH',raw,sy[4]+i*sy[9])for i in range(sy[5]//sy[9])]
 def name(s):return bytes(raw[ds[4]+s[0]:]).split(b'\0',1)[0]
 old=[(i,s)for i,s in enumerate(syms)if name(s)in [b'ais_adapter_cmd',b'talkman_ais_cmd']];assert len(old)==1;i,s=old[0];assert i==64 and s[1]==0 and s[5]==0
 gh=secs['.gnu.hash'];offset=struct.unpack_from('<I',raw,gh[4]+4)[0];assert i<offset==70
 at=ds[4]+s[0];a=b'ais_adapter_cmd';b=b'talkman_ais_cmd';assert len(a)==len(b)==15
 if name(s)==b:
  inverse=bytearray(raw)
  if sha==CALLBACK_ROUTED:
   # The later AEC loader rename is orthogonal. Undo only its pinned name
   # for this inverse check; retain both changes in the returned library.
   loader=syms[140];assert name(loader)==b'stock_aec_LNLaSpx' and loader[1]==0x29945
   pos=ds[4]+loader[0];inverse[pos:pos+17]=b'aec_load_function'
  inverse[at:at+15]=a;assert hashlib.sha256(inverse).hexdigest()==OLD;return bytes(raw)
 assert sha==OLD,sha
 # No other string is pooled inside this name; preserve every other symbol.
 assert all(j==i or not(s[0]<=v[0]<s[0]+len(a))for j,v in enumerate(syms))
 raw[at:at+15]=b
 assert all(j==i or name(v)==bytes(data[ds[4]+v[0]:]).split(b'\0',1)[0]for j,v in enumerate(syms))
 return bytes(raw)
if __name__=='__main__':
 src=pathlib.Path(sys.argv[1]);dest=pathlib.Path(sys.argv[2]);raw=patch(src.read_bytes());dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(raw)
 print(json.dumps(dict(status='PASS',source_sha256=hashlib.sha256(src.read_bytes()).hexdigest(),patched_sha256=hashlib.sha256(raw).hexdigest(),only_undefined_import_string_changed=True,code_addresses_GNU_hash_relocations_unmodified=True,installed=False)))
