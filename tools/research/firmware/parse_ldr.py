#!/usr/bin/env python3 -I
"""Parse a Blackfin BF52x/BF54x-style LDR boot stream (16-byte block headers).
usage: python3 -I parse_ldr.py <file.ldr> [dump_dir]
If dump_dir is given, writes each DXE's memory image segments as seg_<dxe>_<addr>.bin
(coalescing contiguous blocks) for static analysis only.
"""
import sys, struct, os

FLAGS = [(0x0010, 'SAVE'), (0x0020, 'AUX'), (0x0100, 'FILL'), (0x0200, 'QUICKBOOT'),
         (0x0400, 'CALLBACK'), (0x0800, 'INIT'), (0x1000, 'IGNORE'), (0x2000, 'INDIRECT'),
         (0x4000, 'FIRST'), (0x8000, 'FINAL')]

def region(a):
    if 0xFFA00000 <= a < 0xFFA14000: return 'L1 instr SRAM'
    if 0xFF800000 <= a < 0xFF808000: return 'L1 data A'
    if 0xFF900000 <= a < 0xFF908000: return 'L1 data B'
    if 0xFFB00000 <= a < 0xFFB01000: return 'L1 scratchpad'
    if a < 0x20000000: return 'SDRAM'
    if 0x20000000 <= a < 0x20400000: return 'async bank'
    return '?'

d = open(sys.argv[1], 'rb').read()
dump = sys.argv[2] if len(sys.argv) > 2 else None
off = 0; dxe = -1; n = 0
segs = {}  # dxe -> list of (addr, bytes|fill)
print(f"{'off':>8} {'code':>10} flags{'':<22} {'target':>10} {'count':>9} {'arg':>10} region")
while off + 16 <= len(d):
    code, tgt, cnt, arg = struct.unpack('<4L', d[off:off+16])
    if (code >> 24) != 0xAD:
        print(f"{off:#8x} bad header sign {code:#010x}; stopping"); break
    x = 0
    for b in d[off:off+16]: x ^= b
    fl = '|'.join(nm for bit, nm in FLAGS if code & bit) or '-'
    if code & 0x4000: dxe += 1
    has_payload = not (code & 0x0100)
    print(f"{off:#8x} {code:#010x} {fl:<27} {tgt:#010x} {cnt:#9x} {arg:#010x} {region(tgt)} bcode={code&0xf} hdrxor={'ok' if x==0 else 'BAD'} dxe={dxe}")
    payload = d[off+16:off+16+cnt] if has_payload else None
    if not (code & 0x1000):
        segs.setdefault(dxe, []).append((tgt, cnt, payload, arg, code))
    off += 16 + (cnt if has_payload else 0)
    n += 1
    if code & 0x8000:
        print(f"FINAL block; stream ends at {off:#x} of {len(d):#x}")
        break
print("blocks:", n, "trailing bytes:", len(d) - off)

print("\n== coalesced memory map per DXE ==")
for k, lst in segs.items():
    lst2 = sorted(lst, key=lambda t: t[0])
    cur = None
    out = []
    for tgt, cnt, payload, arg, code in lst2:
        kind = 'fill' if payload is None else 'data'
        if cur and cur[0] + cur[1] == tgt and cur[2] == kind and not (code & 0x800):
            cur[1] += cnt
            if payload is not None: cur[3] += payload
        else:
            cur = [tgt, cnt, kind, bytearray(payload) if payload is not None else None, arg, code]
            out.append(cur)
    for tgt, cnt, kind, payload, arg, code in out:
        print(f"dxe{k} {tgt:#010x}-{tgt+cnt:#010x} {cnt:>9} {kind}{' fill=%#x' % arg if kind=='fill' else ''}{' INIT' if code & 0x800 else ''} {region(tgt)}")
        if dump and payload:
            os.makedirs(dump, exist_ok=True)
            with open(os.path.join(dump, f"seg_dxe{k}_{tgt:08x}.bin"), 'wb') as f:
                f.write(payload)
