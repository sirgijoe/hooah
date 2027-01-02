# FM-pdf

`use pdf` writes PDF 1.4 files and reads PDFs, in pure Hooah. No merging or editing.

```
use pdf

rule main(sys) fails Text
    d = pdf.add_a4(pdf.new_doc())?
    d = pdf.text(d, "Helvetica-Bold", 24.0, 72.0, 760.0, "Hello, PDF")?
    sys.files.write_bytes("hello.pdf", pdf.emit(d)?).or_err("cannot write")?
    r = pdf.open_file(sys.files, "hello.pdf")?
    sys.print(pdf.page_text(r, 0)?)
end
```

## Reading

All but `count_pages` is `fails Text`; messages start with `pdf: `. Pages count from 0.

- `open_file(sys.files, path)`, `open_bytes(b)` -> `Reader`; `count_pages(r)`.
- `page_size(r, i)` -> `.width`, `.height` in points: the MediaBox as shown (turned by `/Rotate`).
- `info(r)` -> `{Text: Text}`: `Title`, `Author`, `Producer`, `CreationDate` ..., only what the file has.
- `page_text(r, i)`: lines top to bottom joined with `\n`, columns one after the other (a guess from the layout); `""` for a page without text, such as a scan (no OCR). An unmapped character is U+FFFD.
- Reads cross-reference tables and streams, object streams, updates; Flate, ASCII85 and ASCIIHex; ToUnicode, WinAnsi, MacRoman, Standard, `/Differences`.
- Errors: encrypted files (even with an empty password), other filters in needed streams, damaged or cut files (no repair), and files past fixed limits (256 MiB; unpacked data, objects, strings and nesting are capped).
- No rendering, images, forms or annotations. Vertical and right-to-left text is not reordered.

## Writing

- A `Doc` is a value: write `d = pdf.text(d, ...)?`. All but `new_doc`, `page_count`, `image_count`, `last_image`, `font_names` is `fails Text`.
- Numbers are `Float` (`72.0`, not `72`), in points, at most +-1000000. Origin bottom-left, y up.
- Drawing goes on the **last** page; colours and line width reset on every page.
- `set_title(d, t)`, `set_author(d, a)`: ASCII and Latin-1 only.
- `add_page(d, w, h)` (3.0 to 14400.0), `add_a4(d)` (595.28 x 841.89), `add_letter(d)` (612 x 792).
- `text(d, font, size, x, y, s)`: one line with its baseline at (x, y); a line break or tab is an error (use `wrap`). `size` above 0.0, at most 1000.0.
- `set_fill_gray(d, g)`, `set_stroke_gray(d, g)`, `set_fill_rgb(d, r, g, b)`, `set_stroke_rgb(d, r, g, b)` (0.0 to 1.0); `set_line_width(d, w)`.
- `line(d, x1, y1, x2, y2)`; `rect(d, x, y, w, h)`, `fill_rect`, `fill_stroke_rect`.
- `add_jpeg(d, bytes)` (8 bit gray or RGB, stored as is; no CMYK, lossless or arithmetic), `add_rgb(d, w, h, bytes)` (`w*h*3`), `add_gray(d, w, h, bytes)` (`w*h`; at most 30000 a side). Raw pixels are not compressed. Then `draw_image(d, last_image(d), x, y, w, h)`; an image is stored once.
- `emit(d)` -> `Bytes`: fails without pages. Deterministic (no dates or ids).

## Text and fonts

- Fonts: `Helvetica`, `Times-Roman`, `Courier` (each with `-Bold`; `-Oblique`, `-BoldOblique`, for Times `-Italic`, `-BoldItalic`), `Symbol`, `ZapfDingbats`. Not embedded.
- Text is WinAnsi (ASCII, Latin-1, euro, curly quotes, dashes, bullet); other characters fail, naming it. `Symbol`, `ZapfDingbats` take ASCII and cannot be measured.
- `text_width(font, size, s)` -> `Float` points; `text_width_units(font, s)` -> `Int` in 1/1000 em. No kerning.
- `wrap(font, size, width, s)` -> `[Text]`: word wrap; `\n` starts a paragraph, runs of spaces become one, a too long word is cut.
- `encode_text(font, s)` -> the escaped PDF string.

No font embedding, curves, rotation, links, transparency, encryption or compression of page content.
