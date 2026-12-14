#!/usr/bin/env python3
"""Makes the image test files of the image plugin (finish plan G3): compiler/tests/image_plugin/data/*.{png,jpg,bmp,gif} and
plugins/image/tests/imgdata.hua (the same small files as base64 text, with the RGBA bytes each one must decode to).
Expected pixels come from the arrays below, never from the decoder under test: PNG, BMP and the GIF files are written by hand
here (or by Pillow where its output is checked against the same arrays); JPEG files come from Pillow and are compared with
Pillow's own decode within a tolerance (JPEG is lossy and decoders differ by a few levels).
Run: python3 -I compiler/tests/image_plugin/gen_fixtures.py <repo root>      (needs Pillow; the test files are committed, so the tests
do not need Python.)"""
import base64, io, os, struct, sys, zlib
from PIL import Image

ROOT = sys.argv[1] if len(sys.argv) > 1 else "."
DATA = os.path.join(ROOT, "compiler/tests/image_plugin/data")
os.makedirs(DATA, exist_ok=True)
files = {}      # name -> bytes
expect = {}     # name -> (w, h, RGBA bytes)

# the base picture: 4 x 3 RGBA
BASE = [
    (255, 0, 0, 255), (0, 255, 0, 255), (0, 0, 255, 255), (255, 255, 255, 255),
    (0, 0, 0, 255), (128, 64, 32, 255), (10, 200, 30, 128), (0, 0, 0, 0),
    (255, 255, 0, 255), (0, 255, 255, 255), (255, 0, 255, 255), (1, 2, 3, 4),
]
BW, BH = 4, 3

def rgba_bytes(px): return bytes(v for p in px for v in p)

def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)

def paeth(a, b, c):
    p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else (b if pb <= pc else c)

def filt_row(ft, row, prev, bpp):
    out = bytearray()
    for i, x in enumerate(row):
        a = row[i - bpp] if i >= bpp else 0
        b = prev[i]
        c = prev[i - bpp] if i >= bpp else 0
        pred = (0, a, b, (a + b) // 2, paeth(a, b, c))[ft]
        out.append((x - pred) & 255)
    return bytes([ft]) + bytes(out)

def pack_row(samples, depth):
    """samples: list of ints (one per sample) -> scanline bytes"""
    if depth == 8: return bytes(samples)
    if depth == 16: return b"".join(struct.pack(">H", s) for s in samples)
    bits = "".join(format(s, "0%db" % depth) for s in samples)
    bits += "0" * (-len(bits) % 8)
    return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))

ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]

def make_png(w, h, ctype, depth, pix, plte=None, trns=None, interlace=False, filters=(0, 1, 2, 3, 4)):
    """pix[y][x] = tuple of samples for the colour type"""
    nsamp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bpp = max(1, nsamp * depth // 8)
    raw = bytearray(); fi = 0
    passes = ADAM7 if interlace else [(0, 0, 1, 1)]
    for (x0, y0, dx, dy) in passes:
        xs = list(range(x0, w, dx)); ys = list(range(y0, h, dy))
        if not xs or not ys: continue
        prev = bytes(len(pack_row([0] * (len(xs) * nsamp), depth)))
        for y in ys:
            row = pack_row([s for x in xs for s in pix[y][x]], depth)
            raw += filt_row(filters[fi % len(filters)], row, prev, bpp); fi += 1
            prev = row
    out = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, 1 if interlace else 0))
    if plte is not None: out += chunk(b"PLTE", bytes(v for c in plte for v in c))
    if trns is not None: out += chunk(b"tRNS", trns)
    return out + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")

def add(name, data, w, h, rgba):
    files[name] = data
    if rgba is not None: expect[name] = (w, h, rgba_bytes(rgba))

# ---- PNG, written by hand so the expected pixels are certain
add("rgba8.png", make_png(BW, BH, 6, 8, [[BASE[y * BW + x] for x in range(BW)] for y in range(BH)]), BW, BH, BASE)
RGB = [(r, g, b, 255) for (r, g, b, a) in BASE]
add("rgb8.png", make_png(BW, BH, 2, 8, [[RGB[y * BW + x][:3] for x in range(BW)] for y in range(BH)]), BW, BH, RGB)
GR = [0, 50, 100, 150, 200, 255, 7, 8, 9, 10, 11, 12]
GRA = [(v, v, v, 255) for v in GR]
add("gray8.png", make_png(BW, BH, 0, 8, [[(GR[y * BW + x],) for x in range(BW)] for y in range(BH)]), BW, BH, GRA)
GA = [(v, (v * 7) % 256) for v in GR]
add("graya8.png", make_png(BW, BH, 4, 8, [[GA[y * BW + x] for x in range(BW)] for y in range(BH)]), BW, BH, [(v, v, v, a) for v, a in GA])
# 16 bit: the decoder keeps the high byte
R16 = [(i * 5000 % 65536, (i * 9000 + 3) % 65536, (i * 700 + 65000) % 65536, (i * 4000 + 100) % 65536) for i in range(12)]
add("rgba16.png", make_png(BW, BH, 6, 16, [[R16[y * BW + x] for x in range(BW)] for y in range(BH)]), BW, BH, [tuple(v >> 8 for v in p) for p in R16])
G16 = [i * 5500 for i in range(12)]
add("gray16.png", make_png(BW, BH, 0, 16, [[(G16[y * BW + x],) for x in range(BW)] for y in range(BH)]), BW, BH, [(v >> 8,) * 3 + (255,) for v in G16])
# palettes: 8, 4, 2 and 1 bit, with and without tRNS
PAL = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255), (10, 20, 30), (200, 100, 50), (1, 1, 1), (9, 9, 9), (250, 250, 0), (0, 250, 250), (250, 0, 250), (77, 88, 99), (5, 5, 5), (6, 6, 6), (7, 7, 7), (8, 8, 8)]
IDX = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]
add("pal8.png", make_png(BW, BH, 3, 8, [[(IDX[y * BW + x],) for x in range(BW)] for y in range(BH)], plte=PAL), BW, BH, [PAL[i] + (255,) for i in IDX])
add("pal4.png", make_png(BW, BH, 3, 4, [[(IDX[y * BW + x],) for x in range(BW)] for y in range(BH)], plte=PAL), BW, BH, [PAL[i] + (255,) for i in IDX])
I2 = [0, 1, 2, 3, 3, 2, 1, 0, 1, 1, 2, 2]
add("pal2.png", make_png(BW, BH, 3, 2, [[(I2[y * BW + x],) for x in range(BW)] for y in range(BH)], plte=PAL[:4]), BW, BH, [PAL[i] + (255,) for i in I2])
I1 = [0, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 0]
add("pal1.png", make_png(BW, BH, 3, 1, [[(I1[y * BW + x],) for x in range(BW)] for y in range(BH)], plte=PAL[:2]), BW, BH, [PAL[i] + (255,) for i in I1])
TR = bytes([255, 128, 0, 64])   # alpha of palette entries 0..3, the rest opaque
TRP = [PAL[i] + ((TR[i] if i < 4 else 255),) for i in IDX]
add("pal8_trns.png", make_png(BW, BH, 3, 8, [[(IDX[y * BW + x],) for x in range(BW)] for y in range(BH)], plte=PAL, trns=TR), BW, BH, TRP)
# a colour key (tRNS for RGB and for grey)
KEY = (255, 255, 255)
add("rgb8_key.png", make_png(BW, BH, 2, 8, [[RGB[y * BW + x][:3] for x in range(BW)] for y in range(BH)], trns=struct.pack(">HHH", *KEY)), BW, BH,
    [p if p[:3] != KEY else (255, 255, 255, 0) for p in RGB])
add("gray8_key.png", make_png(BW, BH, 0, 8, [[(GR[y * BW + x],) for x in range(BW)] for y in range(BH)], trns=struct.pack(">H", 100)), BW, BH,
    [(v, v, v, 0 if v == 100 else 255) for v in GR])
# interlaced (Adam7), every colour type that matters, on an 11 x 9 picture so all seven passes have pixels
IW, IH = 11, 9
IPX = [[(x * 23 % 256, y * 29 % 256, (x * y * 7) % 256, (x * 13 + y * 17 + 100) % 256) for x in range(IW)] for y in range(IH)]
add("rgba8_adam7.png", make_png(IW, IH, 6, 8, IPX, interlace=True), IW, IH, [p for row in IPX for p in row])
add("rgb8_adam7.png", make_png(IW, IH, 2, 8, [[p[:3] for p in row] for row in IPX], interlace=True), IW, IH, [p[:3] + (255,) for row in IPX for p in row])
IG = [[(x * 20 + y * 3,) for x in range(IW)] for y in range(IH)]
add("gray8_adam7.png", make_png(IW, IH, 0, 8, IG, interlace=True, filters=(4, 3, 2, 1, 0)), IW, IH, [(p[0],) * 3 + (255,) for row in IG for p in row])
IP4 = [[(((x + y * 3) % 16),) for x in range(IW)] for y in range(IH)]
add("pal4_adam7.png", make_png(IW, IH, 3, 4, IP4, plte=PAL, interlace=True), IW, IH, [PAL[p[0]] + (255,) for row in IP4 for p in row])
IR16 = [[((x * 3000) % 65536, (y * 7000) % 65536, ((x + y) * 2000) % 65536, 65535) for x in range(IW)] for y in range(IH)]
add("rgba16_adam7.png", make_png(IW, IH, 6, 16, IR16, interlace=True), IW, IH, [tuple(v >> 8 for v in p) for row in IR16 for p in row])
# a 1 x 1 and a wide one-row picture
add("one.png", make_png(1, 1, 6, 8, [[(9, 8, 7, 6)]]), 1, 1, [(9, 8, 7, 6)])
WIDE = [(x * 3 % 256, 255 - x, x, 255) for x in range(70)]
add("wide.png", make_png(70, 1, 2, 8, [[p[:3] for p in WIDE]]), 70, 1, WIDE)
# a larger picture for the fuzz and the size tests: 64 x 48 gradient
LW, LH = 64, 48
LP = [[(x * 4, y * 5, (x + y) * 2 % 256, 255) for x in range(LW)] for y in range(LH)]
add("large.png", make_png(LW, LH, 6, 8, LP), LW, LH, [p for row in LP for p in row])

# the size limits: 16384 is the widest default, 16385 one too many; the last is only a header (16384 x 2049 is 33556... pixels, one row over the pixel limit)
def zeros_png(w, h): return make_png(w, h, 6, 8, [[(0, 0, 0, 0)] * w for _ in range(h)], filters=(0,))
files["wide_16384.png"] = zeros_png(16384, 1)
files["wide_16385.png"] = zeros_png(16385, 1)
files["px_limit.png"] = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 16384, 2049, 8, 6, 0, 0, 0)) + chunk(b"IEND", b"")

# ---- bad PNGs (no expected pixels)
good = files["rgba8.png"]
files["bad_crc.png"] = good[:29] + bytes([good[29] ^ 1]) + good[30:]            # a wrong IHDR checksum is ignored by stb? kept as data, behaviour recorded by the tests
files["no_idat.png"] = good[:33] + chunk(b"IEND", b"")
files["bad_zlib.png"] = good[:8] + good[8:33] + chunk(b"IDAT", b"\x78\x9c" + b"\xff" * 20) + chunk(b"IEND", b"")
files["huge_header.png"] = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 20000, 20000, 8, 6, 0, 0, 0)) + chunk(b"IEND", b"")
files["giant_header.png"] = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 100000, 100000, 8, 6, 0, 0, 0)) + chunk(b"IEND", b"")
files["zero_width.png"] = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 0, 5, 8, 6, 0, 0, 0)) + chunk(b"IEND", b"")
files["bad_depth.png"] = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4, 3, 7, 6, 0, 0, 0)) + chunk(b"IEND", b"")

# ---- BMP: by hand
def bmp(w, h, bpp, rows, pal=None, topdown=False, comp=0, masks=None, hdr=40, extra_pal=0):
    """rows: list of raw (already packed) scanlines, top row first; bottom-up unless topdown"""
    stride = (w * bpp + 31) // 32 * 4
    body = b""
    order = rows if topdown else rows[::-1]
    for r in order: body += r + bytes(stride - len(r))
    palb = b"".join(bytes([b, g, r, 0]) for (r, g, b) in (pal or []))
    mk = b""
    if masks: mk = struct.pack("<IIII", *masks)
    dib = struct.pack("<IiiHHIIiiII", hdr, w, -h if topdown else h, 1, bpp, comp, len(body), 2835, 2835, len(pal or []), 0)
    if hdr == 108: dib = dib + (mk if mk else bytes(16)) + bytes(52)
    elif hdr == 56 or hdr == 52: dib = dib[:40] + mk
    elif masks and comp == 3: dib = dib + mk
    off = 14 + len(dib) + len(palb)
    return b"BM" + struct.pack("<IHHI", off + len(body), 0, 0, off) + dib + palb + body

def rows_of(px, w, h, f): return [b"".join(f(px[y * w + x]) for x in range(w)) for y in range(h)]
add("rgb24.bmp", bmp(BW, BH, 24, rows_of(RGB, BW, BH, lambda p: bytes([p[2], p[1], p[0]]))), BW, BH, RGB)                # rows padded 12 -> 12
add("rgb24_w3.bmp", bmp(3, 3, 24, rows_of(RGB[:9], 3, 3, lambda p: bytes([p[2], p[1], p[0]]))), 3, 3, RGB[:9])             # 9 bytes padded to 12
add("rgb24_topdown.bmp", bmp(BW, BH, 24, rows_of(RGB, BW, BH, lambda p: bytes([p[2], p[1], p[0]])), topdown=True), BW, BH, RGB)
add("bgra32.bmp", bmp(BW, BH, 32, rows_of(BASE, BW, BH, lambda p: bytes([p[2], p[1], p[0], p[3]]))), BW, BH, BASE)
# every alpha zero in a 32 bit BMP means "no alpha channel": the decoder makes it opaque
Z = [(r, g, b, 0) for (r, g, b, a) in BASE]
add("bgra32_noalpha.bmp", bmp(BW, BH, 32, rows_of(Z, BW, BH, lambda p: bytes([p[2], p[1], p[0], 0]))), BW, BH, [(r, g, b, 255) for (r, g, b, a) in Z])
add("pal8.bmp", bmp(BW, BH, 8, [bytes(IDX[y * BW:(y + 1) * BW]) for y in range(BH)], pal=PAL), BW, BH, [PAL[i] + (255,) for i in IDX])
def pack4(v): return bytes((v[i] << 4) | (v[i + 1] if i + 1 < len(v) else 0) for i in range(0, len(v), 2))
add("pal4.bmp", bmp(BW, BH, 4, [pack4(IDX[y * BW:(y + 1) * BW]) for y in range(BH)], pal=PAL), BW, BH, [PAL[i] + (255,) for i in IDX])
def pack1(v): return bytes(int("".join(map(str, (v + [0] * 8)[:8])), 2) for _ in [0]) if len(v) <= 8 else None
add("pal1.bmp", bmp(BW, BH, 1, [pack1(I1[y * BW:(y + 1) * BW]) for y in range(BH)], pal=PAL[:2]), BW, BH, [PAL[i] + (255,) for i in I1])
def c555(p): v = ((p[0] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[2] >> 3); return struct.pack("<H", v)
R555 = [(r & 0xf8 | r >> 5, g & 0xf8 | g >> 5, b & 0xf8 | b >> 5, 255) for (r, g, b, a) in RGB]
add("rgb555.bmp", bmp(BW, BH, 16, rows_of(RGB, BW, BH, c555)), BW, BH, R555)
add("rgb24_v5.bmp", bmp(BW, BH, 24, rows_of(RGB, BW, BH, lambda p: bytes([p[2], p[1], p[0]])), hdr=108), BW, BH, RGB)
# bad / unsupported
files["rle8.bmp"] = bmp(BW, BH, 8, [bytes(4)] * BH, pal=PAL, comp=1)
files["bad_header.bmp"] = b"BM" + bytes(50)
files["bmp_bad_offset.bmp"] = files["rgb24.bmp"][:10] + struct.pack("<I", 4000000) + files["rgb24.bmp"][14:]
files["huge.bmp"] = bmp(BW, BH, 24, rows_of(RGB, BW, BH, lambda p: bytes(3)))[:18] + struct.pack("<ii", 70000, 70000) + bmp(BW, BH, 24, rows_of(RGB, BW, BH, lambda p: bytes(3)))[26:]

# ---- GIF: Pillow writes them; the expected pixels are what was put in
def pal_img(w, h, idx, pal, **kw):
    im = Image.new("P", (w, h)); im.putpalette([v for c in pal for v in c]); im.putdata(idx); return im
def gif_bytes(im, **kw):
    b = io.BytesIO(); im.save(b, "GIF", **kw); return b.getvalue()
GP = PAL[:8]
GI = [0, 1, 2, 3, 4, 5, 6, 7, 7, 6, 5, 4]
add("pal.gif", gif_bytes(pal_img(BW, BH, GI, GP), interlace=False, optimize=False), BW, BH, [GP[i] + (255,) for i in GI])
GI2 = [(i * 5) % 8 for i in range(IW * IH)]
add("pal_interlaced.gif", gif_bytes(pal_img(IW, IH, GI2, GP), interlace=True, optimize=False), IW, IH, [GP[i] + (255,) for i in GI2])
add("pal_transparent.gif", gif_bytes(pal_img(BW, BH, GI, GP), transparency=3, interlace=False, optimize=False), BW, BH, [GP[i] + (255,) if i != 3 else (0, 0, 0, 0) for i in GI])
f1 = pal_img(BW, BH, [0] * 12, GP); f2 = pal_img(BW, BH, [1] * 12, GP); f3 = pal_img(BW, BH, [2] * 12, GP)
b = io.BytesIO(); f1.save(b, "GIF", save_all=True, append_images=[f2, f3], duration=100, loop=0, optimize=False); files["anim.gif"] = b.getvalue()
expect["anim.gif"] = (BW, BH, rgba_bytes([GP[0] + (255,)] * 12))
files["bad_header.gif"] = b"GIF89a" + bytes(3)
files["huge.gif"] = b"GIF89a" + struct.pack("<HH", 65535, 65535) + bytes([0x80, 0, 0]) + bytes(6) + b";"

# ---- JPEG: Pillow; four colour quadrants of 16 x 16 pixels in a 32 x 32 picture, so every subsampling has whole blocks of one colour
QUAD = {(0, 0): (255, 0, 0), (1, 0): (0, 255, 0), (0, 1): (0, 0, 255), (1, 1): (240, 240, 20)}
def quad_img():
    im = Image.new("RGB", (32, 32))
    for y in range(32):
        for x in range(32): im.putpixel((x, y), QUAD[(x // 16, y // 16)])
    return im
def grad_img():
    im = Image.new("RGB", (40, 24))
    for y in range(24):
        for x in range(40): im.putpixel((x, y), (x * 6, y * 10, (x + y) * 4))
    return im
def jpg(im, **kw):
    b = io.BytesIO(); im.save(b, "JPEG", **kw); return b.getvalue()
jpeg_ref = {}   # name -> Pillow's own decode
def addj(name, im, **kw):
    data = jpg(im, **kw); files[name] = data
    ref = Image.open(io.BytesIO(data)).convert("RGBA"); jpeg_ref[name] = (ref.width, ref.height, ref.tobytes())
addj("quad_444.jpg", quad_img(), quality=95, subsampling=0)
addj("quad_420.jpg", quad_img(), quality=95, subsampling=2)
addj("quad_422.jpg", quad_img(), quality=95, subsampling=1)
addj("quad_progressive.jpg", quad_img(), quality=95, subsampling=0, progressive=True)
addj("quad_progressive_420.jpg", quad_img(), quality=90, subsampling=2, progressive=True)
addj("grad.jpg", grad_img(), quality=90, subsampling=0)
addj("grad_gray.jpg", grad_img().convert("L"), quality=90)
addj("grad_q10.jpg", grad_img(), quality=10)
addj("grad_odd.jpg", grad_img().crop((0, 0, 37, 21)), quality=85, subsampling=2)   # sizes that are not a multiple of the block
files["huge.jpg"] = bytes([0xFF, 0xD8, 0xFF, 0xC0, 0, 11, 8, 0xFF, 0xFF, 0xFF, 0xFF, 1, 1, 0x11, 0]) + b"\xff\xd9"
# CMYK and 12-bit-ish are not made here (Pillow cannot write arithmetic or 12 bit JPEG)

# ---- not images
files["text.txt"] = b"hello, this is not an image\n"
files["zero.bin"] = bytes(64)
files["webp_like.bin"] = b"RIFF\x24\x00\x00\x00WEBPVP8 " + bytes(40)
files["tga_like.tga"] = bytes([0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 3, 0, 24, 0]) + bytes(36)
files["zip_like.bin"] = b"PK\x03\x04" + bytes(30)

for n, d in files.items():
    open(os.path.join(DATA, n), "wb").write(d)

# the fixtures module: base64 of each file and of each expected RGBA
def ident(n): return n.replace(".", "_").upper()
out = ["// Test files of the image plugin as base64 text (a Text constant can be a literal; `base64.decode_bytes` gives the Bytes back), and the RGBA8",
       "// bytes each one must decode to. Made by compiler/tests/image_plugin/gen_fixtures.py; the files themselves are in",
       "// compiler/tests/image_plugin/data/. Constant FILE_X is the file x.ext (dots become _), EXP_X its expected pixels, REF_X Pillow's own decode of a JPEG.", ""]
for n in sorted(files):
    out.append(f'F_{ident(n)} = "{base64.b64encode(files[n]).decode()}"')
for n in sorted(expect):
    out.append(f'EXP_{ident(n)} = "{base64.b64encode(expect[n][2]).decode()}"')
for n in sorted(jpeg_ref):
    out.append(f'REF_{ident(n)} = "{base64.b64encode(jpeg_ref[n][2]).decode()}"')
open(os.path.join(ROOT, "plugins/image/tests/imgdata.hua"), "w").write("\n".join(out) + "\n")
for n in sorted(files): print(n, len(files[n]))
