# FM-image

`use image` decodes PNG, JPEG, BMP and GIF and encodes PNG and JPEG (a native plugin: stb_image 2.29 and stb_image_write 1.16, public domain, built into the program by one `hua build`; it needs no capability). Every rule is a pure function over `Bytes`: bytes in, a new value out, no file and no network (read and write files with `files.read_bytes` / `files.write_bytes`).

- **Pixel layout (RGBA8):** `image.Image(width, height, pixels Bytes)`; `pixels` is exactly `width * height * 4` bytes, four per pixel in the order red, green, blue, alpha (each 0 to 255, straight alpha, 255 opaque), rows from the top to the bottom, each row left to right, no padding. The pixel at column `x`, row `y` starts at byte `(y * width + x) * 4`. Every decoded image is RGBA whatever the file was (grey, palette, 16 bit, no alpha: alpha 255).
- `image.decode(src Bytes)` -> `Image fails image.Error`; `image.decode_limited(src, max_side, max_pixels)`; `image.info(src)` -> `Info(format, width, height) fails Error` (header only; `format` is `Png`, `Jpeg`, `Bmp` or `Gif`). An animated GIF gives its first frame. 16 bit PNG keeps the high byte. A PNG, JPEG or BMP of any normal kind reads: palette, grey, interlaced, tRNS, progressive JPEG, top-down or palette BMP, 1/4/8/16/24/32 bit BMP. Checksums are not verified.
- **`image.Error`:** `BadData(why)` (empty, cut short, corrupt, a header that is not valid), `TooBig(why)` (larger than the limits, or out of memory), `Unsupported(why)` (not PNG, JPEG, BMP or GIF; arithmetic or 12 bit JPEG; RLE BMP; PNG bit depth other than 1, 2, 4, 8, 16), `Invalid(why)` (a wrong argument: pixels not `width * height * 4` bytes, a crop outside the image, a colour part outside 0 to 255, a size below 1, limits below 1). `decode` never gives `Invalid` and never crashes: any bytes (the fuzz tests try every prefix and many changed bytes of each format) give an `Image` or one of the other three. `?` needs `fails image.Error`.
- **Limits:** `decode` allows `image.MAX_SIDE` (16384) pixels on a side and `image.MAX_PIXELS` (33554432, 128 MB as RGBA) in all; the header is read first, so a small file that claims a huge picture is `TooBig` and nothing is allocated. `decode_limited` takes limits of your own, but no call passes 65535 on a side or 67108864 pixels (256 MB): encoders, `make`, `solid`, `crop` and `resize` refuse more with `TooBig`.
- **Build and check:** `image.make(width, height, pixels)` -> `Image fails Error` (checks the length), `image.solid(width, height, Color(r, g, b, a))`, `image.get_pixel(img, x, y)` -> `Color`, `image.set_pixel(img, x, y, color)` -> a new `Image` (copies every byte: not for filling a picture pixel by pixel). A hand-made `Image(w, h, bytes)` is accepted by every rule and checked there (`Invalid`).
- **Encode:** `image.encode_png(img)` -> `Bytes fails Error` (8 bit RGBA, lossless, the same bytes on every system); `image.encode_jpeg(img, quality)` (1 to 100, outside is moved to the nearest end; no alpha: each pixel is blended over white first; lossy, a decode gives pixels within a few levels, up to about 15 at quality 75 on busy pictures).
- **Pixel work (all return a new `Image`):** `crop(img, x, y, width, height)` (inside the image), `flip_horizontal`, `flip_vertical`, `to_gray` (red = green = blue = (299 r + 587 g + 114 b) / 1000 rounded, alpha kept), `resize(img, width, height, filter)` with `image.Box` (exact area average: the right choice for shrinking) or `image.Bilinear` (smooth enlarging, centres aligned; aliases when shrinking by more than half). Colours are mixed weighted by alpha and rounded to nearest, in whole numbers: the same result on every machine, and a solid colour stays exactly that colour.
- A plugin or program holding an `Image` can hand `pixels` straight to anything that wants RGBA8 (`ui` image drawing, a PDF image, a texture).

```
use image

rule thumbnail(file Bytes) Bytes fails image.Error
    img = image.decode(file)?
    small = image.resize(img, 64, 48, image.Box)?
    image.encode_jpeg(small, 85)
end

rule main(sys) fails Text
    raw = sys.files.read_bytes("photo.png").or_err("cannot read photo.png")?
    info = image.info(raw).or_err("not an image")?
    sys.print(f"{info.width}x{info.height}")
    jpg = thumbnail(raw).or_err("cannot make the thumbnail")?
    sys.files.write_bytes("thumb.jpg", jpg).or_err("cannot write thumb.jpg")?
end
```
