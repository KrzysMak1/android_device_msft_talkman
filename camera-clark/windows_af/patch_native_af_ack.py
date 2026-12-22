#!/usr/bin/env python3
"""Checked, idempotent AF move acknowledgement patch for the pinned Clark core.

This fixes failed direct-DAC feedback globally; it does not install NIPS AF.
The original 24-byte stack/unwind layout and successful relative/DAC moves
are preserved. All library bytes outside these two sites remain identical.
Apply after baseline vendor extraction and before building vendor.img.
"""
import hashlib,pathlib,sys
ORIGINAL='0b6606ae3841022738ed86bed78db2cd2095092d9694f320b7e784c44890cbc7'
PATCHED='e81ac4f8703566250936e819b2810b4fb015115aaae53b21799f4ea07e221b6f'
INTEGRATED='f02935f2be480fa39fbc05c0ee957246297bcebcce7dc34725e2b1f7630e2ad3'
TIMING_ROUTED='1ca409cd6c6fb7c99cb62ed18b5a867666ad26f819d4be93cea889afc5287aca'
AEC_CALLBACK_ROUTED='f32263a1eefae6c17f96bf027438549213c773dd8af40490f5faf796fa468db8'
SITES=((0x8434,bytes.fromhex('70b582b0'),bytes.fromhex('73b50d46')),
       (0x8440,bytes.fromhex('0d46'),bytes.fromhex('0840')))
def patch(data):
 digest=hashlib.sha256(data).hexdigest()
 if digest in (PATCHED,INTEGRATED,TIMING_ROUTED,AEC_CALLBACK_ROUTED):return data
 if digest!=ORIGINAL:raise ValueError('Unknown AF core; refusing binary patch')
 out=bytearray(data)
 for offset,old,new in SITES:
  if out[offset:offset+len(old)]!=old:raise ValueError('Unexpected instruction bytes')
  out[offset:offset+len(new)]=new
 if hashlib.sha256(out).hexdigest()!=PATCHED:raise ValueError('Patched core hash mismatch')
 return bytes(out)
if __name__=='__main__':
 if len(sys.argv) not in (2,3):raise SystemExit('Usage: patch_native_af_ack.py INPUT [OUTPUT]')
 source=pathlib.Path(sys.argv[1]);dest=pathlib.Path(sys.argv[2])if len(sys.argv)==3 else source
 dest.write_bytes(patch(source.read_bytes()))
 print(hashlib.sha256(dest.read_bytes()).hexdigest(),dest)
