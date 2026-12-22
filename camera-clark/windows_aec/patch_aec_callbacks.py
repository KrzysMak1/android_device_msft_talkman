"""Expose the original AEC loader under an equal-length/equal-GNU-hash name.
Only17 dynstr bytes change; no code, table, relocation, size or address moves.
The real exported wrapper is found in the existing AF dependency by dlsym.
Its original loader then supplies and verifies every native callback.
"""
import pathlib,struct,hashlib,sys,json
OLD_SHA='1ca409cd6c6fb7c99cb62ed18b5a867666ad26f819d4be93cea889afc5287aca'
OLD=b'aec_load_function';NEW=b'stock_aec_LNLaSpx'
def gnu_hash(value):
 h=5381
 for c in value:h=(h*33+c)&0xffffffff
 return h
def patch(data):
 assert len(OLD)==len(NEW)==17 and gnu_hash(OLD)==gnu_hash(NEW)==0x72b483d2
 b=bytearray(data);e=struct.unpack_from('<16sHHIIIIIHHHHHH',b);assert e[0][:5]==b'\x7fELF\x01'and e[2]==40
 ss=[struct.unpack_from('<10I',b,e[6]+i*e[11])for i in range(e[12])];st=ss[e[13]];strings=b[st[4]:st[4]+st[5]]
 secs={bytes(strings[s[0]:]).split(b'\0',1)[0].decode():s for s in ss};assert '.hash'not in secs
 sy,ds=secs['.dynsym'],secs['.dynstr'];symbols=[struct.unpack_from('<IIIBBH',b,sy[4]+i*sy[9])for i in range(sy[5]//sy[9])]
 def name(s):return bytes(b[ds[4]+s[0]:]).split(b'\0',1)[0]
 targets=[(i,s)for i,s in enumerate(symbols)if name(s)in [OLD,NEW]];assert len(targets)==1
 i,s=targets[0];assert i==140 and s[1]==0x29945 and s[2]==72 and s[3:]==(18,0,13)
 at=ds[4]+s[0]
 if name(s)==NEW:
  original=bytearray(b);original[at:at+17]=OLD;assert hashlib.sha256(original).hexdigest()==OLD_SHA;return bytes(b)
 assert hashlib.sha256(b).hexdigest()==OLD_SHA
 assert all(j==i or not(s[0]<=v[0]<s[0]+17)for j,v in enumerate(symbols))
 b[at:at+17]=NEW
 assert all(j==i or name(v)==bytes(data[ds[4]+v[0]:]).split(b'\0',1)[0]for j,v in enumerate(symbols))
 return bytes(b)
if __name__=='__main__':
 src=pathlib.Path(sys.argv[1]);dst=pathlib.Path(sys.argv[2]);original=src.read_bytes();result=patch(original);dst.parent.mkdir(parents=True,exist_ok=True);dst.write_bytes(result)
 print(json.dumps(dict(status='PASS',source_sha256=hashlib.sha256(original).hexdigest(),sha256=hashlib.sha256(result).hexdigest(),name=NEW.decode(),GNU_hash_unchanged=True,code_GOT_PLT_relocations_addresses_unchanged=True,installed=False)))
