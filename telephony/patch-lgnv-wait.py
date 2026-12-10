#!/usr/bin/env python3
"""Bound the absent LGE NV service discovery wait on Lumia's Windows MPSS.

This is a timeout-only edit to the original 64-bit donor library. It retains
real QMI service discovery, the complete service-present path, the native
failure/cleanup path and all return values. Never claims an NV connection.
"""
import argparse, hashlib, json, struct
from pathlib import Path

ORIGINAL = '55db8dad0c46ec66cabae436524a774033817be1e4e3efe736f72fa31f2d1437'
OFFSET = 0xec4
BEFORE = bytes.fromhex('f6038052')  # mov w22,#31: 30*(sleep1 + condwait1)
AFTER = bytes.fromhex('76008052')   # mov w22,#3: 2*(sleep1 + condwait1)
def sha(data): return hashlib.sha256(data).hexdigest()

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('input',type=Path);p.add_argument('output',type=Path)
p.add_argument('--manifest',type=Path,required=True)
a=p.parse_args();src=a.input.read_bytes()
assert sha(src)==ORIGINAL, 'Refuse any library other than the verified original'
assert len(src)==14064 and src[:6]==b'\x7fELF\x02\x01'
assert struct.unpack_from('<H',src,18)[0]==183, 'Require AArch64 ELF'
assert src[OFFSET:OFFSET+4]==BEFORE
assert src[0xf18:0xf28]==bytes.fromhex('d606007100130054200080521fffff97'), 'Require original retry/timeout path'
dst=src[:OFFSET]+AFTER+src[OFFSET+4:]
assert len(dst)==len(src) and [i for i,(x,y) in enumerate(zip(src,dst)) if x!=y]==[OFFSET,OFFSET+1]
a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_bytes(dst)
manifest={'original_sha256':sha(src),'patched_sha256':sha(dst),'bytes':len(dst),
          'instruction_offset':OFFSET,'before_instruction':BEFORE.hex(),'after_instruction':AFTER.hex(),
          'absent_service_poll_count_before':31,'absent_service_poll_count_after':3,
          'maximum_scheduled_wait_seconds_before':60,'maximum_scheduled_wait_seconds_after':4,
          'native_QMI_service_queries_cleanup_and_failure_return_unchanged':True,
          'no_NV_value_read_or_write_added':True,'no_success_or_state_fabricated':True,
          'scope':'64-bit libvss_nv_core.so used by this RM-1104 RIL; not a generic donor firmware fix'}
a.manifest.write_text(json.dumps(manifest,indent=2)+'\n')
print(json.dumps(manifest,indent=2))
