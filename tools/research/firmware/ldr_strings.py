#!/usr/bin/env python3 -I
"""Emit printable ASCII strings (>=N chars) from LDR payload blocks with their load (virtual) addresses.
usage: python3 -I ldr_strings.py <file.ldr> [minlen=5]   -> lines: <vaddr> <ldr_offset> <string>"""
import sys, struct, re
d=open(sys.argv[1],'rb').read(); n=int(sys.argv[2]) if len(sys.argv)>2 else 5
off=0; mem=[]
while off+16<=len(d):
    code,tgt,cnt,arg=struct.unpack('<4L',d[off:off+16])
    if code>>24!=0xAD: break
    fill=code&0x100
    if not fill and not code&0x1000 and cnt: mem.append((tgt,off+16,d[off+16:off+16+cnt]))
    off+=16+(0 if fill else cnt)
    if code&0x8000: break
# coalesce contiguous
mem.sort(); out=[]
for t,o,p in mem:
    if out and out[-1][0]+len(out[-1][2])==t: out[-1][2]+=p
    else: out.append([t,o,bytearray(p)])
pat=re.compile(rb'[\x20-\x7e\t]{%d,}'%n)
for t,o,p in out:
    for m in pat.finditer(bytes(p)):
        print(f"{t+m.start():08x} {m.group().decode('ascii')}")
