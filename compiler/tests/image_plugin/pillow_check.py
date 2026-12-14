# pillow_check.py <data folder> <out folder>: the files the image plugin wrote (run.sh -> real_disk.hua) must be valid for a second, independent
# decoder. For each test file the plugin decoded, <out>/<name>.png (our PNG encoder) must read in Pillow as the same RGBA pixels the plugin decoded
# (checked against Pillow's own decode of the original for the lossless formats), and <out>/<name>.jpg (our JPEG encoder) must read in Pillow as the
# picture within a tolerance (JPEG is lossy). Prints "pillow ok N files" or the first problems and exits 1; exits 0 with a note when Pillow is missing.
import os, sys
try:
    from PIL import Image
except Exception:
    print("note image_plugin: Pillow is not installed; the cross-check with a second decoder is skipped"); sys.exit(0)
data, out = sys.argv[1], sys.argv[2]
bad = []; n = 0
def rgba(path):
    im = Image.open(path); im.load(); return im.convert("RGBA")
def clean(im):   # RGB of a fully transparent pixel does not matter
    px = list(im.get_flattened_data()); return [(0, 0, 0, 0) if p[3] == 0 else p for p in px]
for name in sorted(os.listdir(data)):
    png = os.path.join(out, name + ".png"); jpg = os.path.join(out, name + ".jpg")
    if not os.path.exists(png): continue
    n += 1
    try:
        ours = rgba(png)
    except Exception as e:
        bad.append(f"{name}: Pillow cannot read our PNG: {e}"); continue
    try:
        theirs = rgba(os.path.join(data, name))
    except Exception:
        theirs = None
    lossless = name.endswith((".png", ".bmp", ".gif"))
    skip = any(t in name for t in ("16", "555", "bgra32"))   # Pillow reads 16 bit, 5-5-5 and 32 bit BMP alpha differently (clips, rescales, ignores alpha)
    if theirs is not None and ours.size == theirs.size and not skip:
        a, b = clean(ours), clean(theirs)
        if lossless and a != b:
            bad.append(f"{name}: our PNG is not Pillow's decode of the original")
        elif not lossless:
            d = max((abs(x - y) for p, q in zip(a, b) for x, y in zip(p, q)), default=0)
            if d > (3 if name.endswith(".jpg") else 8): bad.append(f"{name}: differs from Pillow's decode by {d}")
    try:
        j = rgba(jpg)
    except Exception as e:
        bad.append(f"{name}: Pillow cannot read our JPEG: {e}"); continue
    if j.size != ours.size: bad.append(f"{name}: JPEG size differs")
    else:
        if ours.width >= 32 and ours.height >= 32:
            # the second decoder and ours must agree on our JPEG (the plugin wrote its own decode of it as <name>.jpg.rgba). Not checked for tiny
            # pictures: with chroma subsampling the two decoders treat the last rows and columns differently (up to 100 levels on a 4 x 3 picture)
            mine = open(jpg + ".rgba", "rb").read(); theirs_j = j.tobytes()
            d = max((abs(x - y) for x, y in zip(mine, theirs_j)), default=0) if len(mine) == len(theirs_j) else 1000
            if d > 3: bad.append(f"{name}: Pillow and the plugin read our JPEG differently by {d}")
            # and the JPEG is of the picture blended over white
            flat = [tuple((c * p[3] + 255 * (255 - p[3]) + 127) // 255 for c in p[:3]) for p in ours.get_flattened_data()]
            diffs = [abs(x - y) for p, q in zip(flat, j.get_flattened_data()) for x, y in zip(p, q[:3])]
            mean = sum(diffs) / max(1, len(diffs))   # a mean: next to a hard colour edge, chroma subsampling smears one pixel (100+ levels there)
            if mean > 6: bad.append(f"{name}: our JPEG is {mean:.1f} levels away from the picture on average")
if bad:
    print("pillow check failed:"); print("\n".join(bad[:10])); sys.exit(1)
print(f"pillow ok {n} files")
