#!/usr/bin/env python3
"""Pinned Clark GET-only alias20; kernel+14 remains genuine G_SESSION_ID."""
import hashlib,pathlib,sys
ORIGINAL='092c3525fd5e39ea7a0b4766a7fd06050940b8a683f7953cb618dacd591b9832'
PATCHED='74965e9b7864f195b4236138c452b098333ba74793397d0e2a54c889d11bfec8'
if len(sys.argv) not in [2,3]:raise SystemExit('usage: patch_getparm_dispatch.py input.so [output.so]')
source=pathlib.Path(sys.argv[1]);dest=pathlib.Path(sys.argv[-1]);data=bytearray(source.read_bytes())
digest=hashlib.sha256(data).hexdigest()
if digest not in [ORIGINAL,PATCHED]:raise SystemExit('Unknown liboemcamera.so hash; refusing an ABI guess: '+digest)
assert data[0x60ee:0x60f0]==bytes.fromhex('0e21') # SET14 unchanged
if digest==ORIGINAL:
 assert data[0x622a:0x622c]==bytes.fromhex('0e24') # GET comparator r4
 data[0x622a:0x622c]=bytes.fromhex('1424')
assert hashlib.sha256(data).hexdigest()==PATCHED
if dest!=source or digest!=PATCHED:dest.write_bytes(data)
print('Verified GET-only alias20:',PATCHED)
