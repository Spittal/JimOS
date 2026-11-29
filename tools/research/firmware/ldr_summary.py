#!/usr/bin/env python3 -I
"""Summarise parse_ldr.py block listing: merge ranges with gaps < 64KiB, report data/fill bytes.
usage: python3 -I ldr_summary.py <blocks.txt>"""
import sys,re
rows=[]
for l in open(sys.argv[1]):
    m=re.match(r'dxe(\d+) (0x[0-9a-f]+)-(0x[0-9a-f]+)\s+(\d+) (data|fill)(.*)',l)
    if m: rows.append((int(m[1]),int(m[2],16),int(m[3],16),m[5],m[6].strip()))
rows.sort()
cur=None
def flush(c):
    if c: print(f"dxe{c[0]} {c[1]:#010x}-{c[2]:#010x} span={c[2]-c[1]:>9} data={c[3]:>8} fill={c[4]:>9} nblk={c[5]} {c[6]}")
for d,a,e,k,rest in rows:
    reg=rest.split('INIT')[-1].replace('fill=0x0','').strip()
    reg=re.sub(r'fill=0x[0-9a-f]+','',reg).strip()
    if cur and cur[0]==d and a-cur[2]<0x10000 and e-a<0x100000 or (cur and cur[0]==d and a==cur[2] and k=='data' and e-a<0x100000):
        cur[2]=max(cur[2],e); cur[3]+= (e-a) if k=='data' else 0; cur[4]+=(e-a) if k=='fill' else 0; cur[5]+=1
    else:
        flush(cur); cur=[d,a,e,(e-a) if k=='data' else 0,(e-a) if k=='fill' else 0,1,reg]
flush(cur)
