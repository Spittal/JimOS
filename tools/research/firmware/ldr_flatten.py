#!/usr/bin/env python3 -I
"""Build flat memory images from an LDR (applies FILL blocks) and profile code density.
usage: python3 -I ldr_flatten.py <file.ldr> <outdir> <prefix>
Writes <prefix>_<base>.bin for each region (SDRAM range actually touched by data, L1 code, L1 data A/B)."""
import sys, struct, os
d=open(sys.argv[1],'rb').read(); outdir=sys.argv[2]; pre=sys.argv[3]
blocks=[]; off=0
while off+16<=len(d):
    code,tgt,cnt,arg=struct.unpack('<4L',d[off:off+16])
    if code>>24!=0xAD: break
    fill=code&0x100
    if not code&0x1000 and cnt: blocks.append((tgt,cnt,None if fill else d[off+16:off+16+cnt],arg))
    off+=16+(0 if fill else cnt)
    if code&0x8000: break
regions={'sdram':(0x00000000,0x04000000),'l1code':(0xffa00000,0xffa14000),'l1da':(0xff800000,0xff808000),'l1db':(0xff900000,0xff908000)}
for name,(lo,hi) in regions.items():
    bl=[b for b in blocks if lo<=b[0]<hi and b[2] is not None]
    if not bl: continue
    base=min(b[0] for b in bl)&~0xffff; end=max(b[0]+b[1] for b in bl)
    img=bytearray(end-base)
    for t,c,p,a in blocks:
        if lo<=t<hi and t>=base and t+c<=end:
            if p is None: img[t-base:t-base+c]=(struct.pack('<L',a)*((c+3)//4))[:c]
            else: img[t-base:t-base+c]=p
    fn=os.path.join(outdir,f"{pre}_{name}_{base:08x}.bin"); open(fn,'wb').write(img)
    print(fn,len(img))
    # code-density profile: count LINK (0xE800 imm16) / UNLINK (E801 0000) / RTS (0010) per 64KiB
    prof=[]
    for pg in range(0,len(img),0x10000):
        ch=img[pg:pg+0x10000]; link=unl=rts=0
        for i in range(0,len(ch)-3,2):
            w=ch[i]|ch[i+1]<<8
            if w==0xE800: link+=1
            elif w==0xE801 and ch[i+2]==0 and ch[i+3]==0: unl+=1
            elif w==0x0010: rts+=1
        nz=sum(1 for x in ch if x)
        if nz: prof.append(f"  {base+pg:08x}: nonzero={nz:6d} LINK={link:4d} UNLINK={unl:4d} RTS={rts:4d}")
    print('\n'.join(prof))
