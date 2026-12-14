#!/usr/bin/env python3
"""Generate plugins/unicode/data/unidata.bin from Python's unicodedata (Unicode version printed and stored in the header).
usage: python3 -I gen_data.py <out file>      (run it again with a newer Python, or `import unicodedata2 as unicodedata`, to refresh)
All numbers are big-endian. Layout:
  0   magic "HUN1"; 4 Unicode major, 5 minor, 6 update; 7 zero
  8   u32 offset of each section: 8 CCC, 12 canonical decomposition, 16 compatibility decomposition, 20 composition, 24 case folding, 28 pool
  section CCC:    u32 n, then n * (u24 code point, u8 combining class), sorted, only class != 0
  section CANON:  u32 n, then n * (u24 cp, u8 length, u24 byte offset into pool): full canonical decomposition (NFD of the char), Hangul syllables left out
  section COMPAT: same, for chars whose full compatibility decomposition (NFKD) differs from NFD; Hangul left out
  section COMP:   u32 n, then n * (u24 first, u24 second, u24 composite), sorted by (first, second): the primary composites (no exclusions)
  section FOLD:   u32 n, then n * (u24 cp, u8 length, u24 offset): str.casefold (full case folding, C+F) where it changes the char
  pool: u24 code points
"""
import sys, unicodedata, struct
ud = unicodedata
MAXCP = 0x110000
def hangul(c): return 0xAC00 <= c <= 0xD7A3
def u24(x): return struct.pack(">I", x)[1:]
def u32(x): return struct.pack(">I", x)
pool = bytearray(); pool_idx = {}
def pool_add(cps):
    key = tuple(cps)
    if key in pool_idx: return pool_idx[key]
    off = len(pool)
    for c in cps: pool.extend(u24(c))
    pool_idx[key] = off
    return off
ccc = bytearray(); nccc = 0
canon = bytearray(); ncanon = 0
compat = bytearray(); ncompat = 0
comp = []
fold = bytearray(); nfold = 0
for c in range(MAXCP):
    if 0xD800 <= c <= 0xDFFF: continue
    ch = chr(c)
    k = ud.combining(ch)
    if k: ccc += u24(c) + bytes([k]); nccc += 1
    if hangul(c): continue
    d = ud.normalize("NFD", ch); kd = ud.normalize("NFKD", ch)
    if d != ch:
        cps = [ord(x) for x in d]; assert len(cps) < 256
        canon += u24(c) + bytes([len(cps)]) + u24(pool_add(cps)); ncanon += 1
    if kd != d:
        cps = [ord(x) for x in kd]; assert len(cps) < 256
        compat += u24(c) + bytes([len(cps)]) + u24(pool_add(cps)); ncompat += 1
    dec = ud.decomposition(ch)
    if dec and not dec.startswith("<"):
        parts = [int(x, 16) for x in dec.split()]
        if len(parts) == 2 and ud.normalize("NFC", ch) == ch:
            comp.append((parts[0], parts[1], c))
    f = ch.casefold()
    if f != ch:
        cps = [ord(x) for x in f]; assert len(cps) < 256
        fold += u24(c) + bytes([len(cps)]) + u24(pool_add(cps)); nfold += 1
comp.sort()
compb = b"".join(u24(a) + u24(b) + u24(r) for a, b, r in comp)
secs = [u32(nccc) + bytes(ccc), u32(ncanon) + bytes(canon), u32(ncompat) + bytes(compat), u32(len(comp)) + compb, u32(nfold) + bytes(fold), bytes(pool)]
head = b"HUN1" + bytes(int(x) for x in ud.unidata_version.split(".")) + b"\0"
pos = 32; offs = []
for s in secs: offs.append(pos); pos += len(s)
out = head + b"".join(u32(o) for o in offs) + bytes(32 - 8 - 24)
out += b"".join(secs)
open(sys.argv[1], "wb").write(out)
print("unicode", ud.unidata_version, "bytes", len(out), "offsets", offs, "counts ccc/canon/compat/comp/fold", nccc, ncanon, ncompat, len(comp), nfold)
