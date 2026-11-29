#!/usr/bin/env python3 -I
"""Static unpacker for Teenage Engineering OP-1 .op1 firmware.
usage: python3 -I unpack_op1.py <fw.op1> <out_tar_path> <extract_dir>
Layout verified: [u32 LE CRC-32 of everything after it][LZMA "alone" stream][tar]
Never executes anything; refuses unsafe tar members.
"""
import sys, struct, binascii, lzma, tarfile, os, io, hashlib

fw, tar_out, outdir = sys.argv[1], sys.argv[2], sys.argv[3]
data = open(fw, 'rb').read()
stored = struct.unpack('<L', data[:4])[0]
calc = binascii.crc32(data[4:]) & 0xffffffff
print(f"file size       : {len(data)}")
print(f"stored crc32 LE : {stored:#010x}")
print(f"calc crc32[4:]  : {calc:#010x}  match={stored == calc}")
props = data[4]
dict_size, unc = struct.unpack('<LQ', data[5:17])
lc = props % 9; lp = (props // 9) % 5; pb = props // 45
print(f"lzma props byte : {props:#x} -> lc={lc} lp={lp} pb={pb}")
print(f"lzma dict size  : {dict_size:#x} ({dict_size})")
print(f"lzma unc size   : {unc:#x}")
dec = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE)
raw = dec.decompress(data[4:])
print(f"decompressed    : {len(raw)} bytes eof={dec.eof} unused={len(dec.unused_data)}")
print(f"tar sha256      : {hashlib.sha256(raw).hexdigest()}")
print(f"tar magic @257  : {raw[257:265]!r}")
with open(tar_out, 'wb') as f:
    f.write(raw)
tf = tarfile.open(fileobj=io.BytesIO(raw))
root = os.path.realpath(outdir)
n = 0
for m in tf.getmembers():
    dest = os.path.realpath(os.path.join(root, m.name))
    if not (dest == root or dest.startswith(root + os.sep)):
        print("SKIP unsafe path", m.name); continue
    if m.isdir():
        os.makedirs(dest, exist_ok=True)
    elif m.isreg():
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, 'wb') as f:
            f.write(tf.extractfile(m).read())
        os.chmod(dest, 0o644)
        n += 1
    else:
        print("SKIP non-regular", m.name, m.type)
    print(f"{m.type!r} {m.mode:o} {m.uid}/{m.gid} {m.uname}/{m.gname} {m.size:>9} {m.mtime} {m.name}")
print("files written:", n)
