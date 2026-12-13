# FM-pdf

`use pdf` writes PDF 1.4 files in pure Hooah. **Write only**: reading, merging or editing PDFs is out of scope. It is pure (no capability): `emit(doc)` returns `Bytes`, and you write them with `sys.files.write_bytes(path, bytes)`.

```
use pdf

rule main(sys) fails Text
    d = pdf.new_doc()
    d = pdf.set_title(d, "Hello")?
    d = pdf.add_a4(d)?
    d = pdf.text(d, "Helvetica-Bold", 24.0, 72.0, 760.0, "Hello, PDF")?
    d = pdf.set_stroke_rgb(d, 0.0, 0.0, 1.0)?
    d = pdf.line(d, 72.0, 750.0, 523.0, 750.0)?
    lines = pdf.wrap("Times-Roman", 12.0, 451.0, "A long paragraph that wraps inside the page margins.")?
    y = 720.0
    each ln from lines
        d = pdf.text(d, "Times-Roman", 12.0, 72.0, y, ln)?
        y = y - 14.0
    end
    b = pdf.emit(d)?
    sys.files.write_bytes("hello.pdf", b).or_err("could not write hello.pdf")?
end
```

## Rules of the API

- A `Doc` is a value. Every call that changes it returns the new `Doc`: write `d = pdf.text(d, ...)?` (dropping the result loses the change). Every call except `new_doc`, `page_count`, `image_count`, `last_image` and `font_names` is `fails Text`; messages start with `pdf: `.
- Numbers are `Float`: write `72.0`, never `72` (the checker rejects an `Int` there). Units are points (1/72 inch); the origin is the bottom-left corner of the page; y grows upward. Coordinates may be negative; a number beyond +-1000000 fails. Output keeps up to 3 decimals.
- Drawing calls draw on the **last** page added. Fill and stroke colours, line width start black / 1 point on every new page (the PDF graphics state resets per page), so set them again after `add_page`.
- Output is deterministic: no dates, no random ids.

## Calls

- `new_doc()` -> `Doc`. `set_title(d, t)`, `set_author(d, a)`: ASCII and Latin-1 only.
- `add_page(d, width, height)` (each 3.0 to 14400.0), `add_a4(d)` (595.28 x 841.89), `add_letter(d)` (612 x 792). `page_count(d)`.
- `text(d, font, size, x, y, s)`: one line, baseline starting at (x, y), in the current fill colour. A line break or tab in `s` is an error: split with `wrap` and draw each line. `size` is above 0.0 and at most 1000.0.
- `set_fill_gray(d, g)`, `set_stroke_gray(d, g)` (0.0 black to 1.0 white); `set_fill_rgb(d, r, g, b)`, `set_stroke_rgb(d, r, g, b)` (each 0.0 to 1.0); `set_line_width(d, w)`.
- `line(d, x1, y1, x2, y2)`; `rect(d, x, y, w, h)` outlines, `fill_rect(...)` fills, `fill_stroke_rect(...)` does both; (x, y) is the bottom-left corner, w and h not negative.
- Images: `add_jpeg(d, bytes)`, `add_rgb(d, width, height, bytes)`, `add_gray(d, width, height, bytes)` register an image; its number is `last_image(d)` (0, 1, 2 ... in the order added; `image_count(d)`). Then `draw_image(d, id, x, y, w, h)` places it with its bottom-left corner at (x, y) scaled to w x h; the same image may be drawn many times and is stored once.
  - JPEG: baseline, extended-sequential or progressive, 8 bit, gray or RGB. The file bytes are stored untouched (DCTDecode). CMYK, 12-bit, lossless and arithmetic JPEG fail. Read the file with `sys.files.read_bytes(path)`.
  - Raw: 8-bit pixels, rows top to bottom, no padding; `add_rgb` needs `w * h * 3` bytes, `add_gray` `w * h`. Stored with FlateDecode in stored (uncompressed) deflate blocks, so the file is about as big as the pixels.
- `emit(d)` -> `Bytes fails Text`: the finished file (header, objects, cross-reference table with exact byte offsets, trailer). Fails when there are no pages.

## Text and fonts

- Fonts, by name: `Helvetica`, `Helvetica-Bold`, `Helvetica-Oblique`, `Helvetica-BoldOblique`, `Times-Roman`, `Times-Bold`, `Times-Italic`, `Times-BoldItalic`, `Courier`, `Courier-Bold`, `Courier-Oblique`, `Courier-BoldOblique`, `Symbol`, `ZapfDingbats` (`font_names()` lists them). Any other name fails. They are not embedded; every viewer has them.
- Text is encoded as WinAnsi (Windows-1252): ASCII, Latin-1 (`é`, `ñ`, `ß`, no-break space) and the Windows punctuation set (euro, curly quotes, en/em dash, bullet, ellipsis, trademark). Any other character fails with `pdf: character 'X' at position N is not in WinAnsi ...`. `Symbol` and `ZapfDingbats` take ASCII only (their built-in glyph sets), and cannot be measured.
- `encode_text(font, s)` -> the PDF literal string including the parentheses; `(`, `)` and `\` are escaped, codes 128 to 255 are written as `\ooo` octal, so the file stays ASCII outside image data.
- `text_width_units(font, s)` -> `Int fails Text`, in 1/1000 em, exact. `text_width(font, size, s)` -> `Float fails Text` = units * size / 1000. Tables are the Adobe standard-14 metrics for Helvetica, Helvetica-Bold, Times-Roman, Times-Bold, Times-Italic, Times-BoldItalic; the Oblique variants share Helvetica's widths, every Courier is 600. No kerning (the viewer does not kern either).
- `wrap(font, size, width, s)` -> `[Text] fails Text`: greedy word wrap into lines no wider than `width` points. `\n` or `\r\n` start a new paragraph (an empty paragraph gives an empty line, `"ab\n"` gives `["ab", ""]`); runs of spaces collapse to one and leading and trailing spaces are dropped; a word wider than the width is cut between characters; an empty text gives `[""]`. Draw the lines yourself, `size * 1.2` apart is a usual line height.

## Limits in v0.1

- No font embedding, so no characters outside WinAnsi (no CJK, Cyrillic, Greek, Arabic...). No kerning, no justified text, no rotated text, no text clipping.
- No curves, circles, paths, dash patterns, clipping, transparency, gradients, links, bookmarks, forms, encryption, page rotation or per-page boxes. Rectangles and straight lines only.
- No compression: content streams are plain, raw images are stored (use JPEG when size matters). No JPEG with CMYK or other than 8 bits; no PNG (decode it elsewhere and pass `add_rgb`).
- Colours and widths are not tracked: there is no `save`/`restore`; set them again where needed.
- A document is built in memory: very large raw images (hundreds of megabytes) are not practical. `add_rgb` / `add_gray` are limited to 30000 x 30000 pixels by the check, not by memory.
- Info dictionary has Title, Author and a fixed Producer only; no dates (keeps output reproducible).

## Notes found while writing it

- `data` is a reserved word, so a parameter or field named `data` does not compile (the plugin uses `blob`).
- Text has no code-point function, so characters are mapped through a lookup string of the 224 WinAnsi characters.
- `Text(0.000001)` gives `1e-06`; the plugin formats numbers itself with `.fixed(3)` and strips zeros.
- Do not name a record field `values` or `keys` in your own code that you read as `p.values`.
