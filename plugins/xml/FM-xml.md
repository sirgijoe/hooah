# FM-xml

`use xml` reads, queries and writes XML, a strict safe subset. It is pure: no capability, no file or network access. Read a file from `sys.files` or `sys.http` yourself and pass the text in.

- `xml.parse(txt)` -> `xml.Node fails Text`. The result is the root element. Errors read `line:col: what is wrong; what to write`. Well-formed or an error: matching tags, quoted attributes, one root, no duplicate attributes, a space between attributes, no raw `<` or `&` in data, `]]>` not in text, `--` not in a comment.
- No DTD: `<!DOCTYPE` is an error. Only `&amp; &lt; &gt; &quot; &apos;` and numeric references (`&#65;`, `&#x41;`, only characters XML allows) are known; any other `&name;` is an error. No XPath, schema or external files.
- The `<?xml version="1.0" encoding="UTF-8" standalone="yes"?>` declaration is checked (UTF-8 only) and dropped; comments and processing instructions outside the root are checked and dropped. A leading byte order mark is skipped. `\r\n` and `\r` read as `\n`; a tab or newline in an attribute value reads as a space (write `&#9;` / `&#10;` to keep it). Text is kept exactly, including blank space between elements.
- Namespaces are not resolved: `svg:rect` is just a tag name and `xmlns:svg` just an attribute. Names allow ASCII letters, digits, `_ : - .` and any non-ASCII character (digits, `-` and `.` not first).
- `xml.Node` is `Element(tag, attrs {Text: Text}, kids [Node])`, `TextNode(txt)`, `CData(txt)`, `Comment(txt)` or `PI(target, body)`. Build trees with these directly. `<a/>` and `<a></a>` read the same.
- `xml.emit(node)` -> `Text` writes it back: attributes sorted (the written order is not kept), text and attribute values escaped, an element with no kids as `<a/>`. For any tree `parse` made, `parse(emit(n))` gives `n` back. Hand-built trees are not checked: a bad tag name, `--` in a comment or `?>` in a PI is written as given.
- `xml.escape(txt)` escapes `& < > "`.
- `xml.tag(node)` -> `Text?` (element only); `xml.attr(node, name)` -> `Text?`; `xml.attrs(node)` -> `{Text: Text}`; `xml.kids(node)` -> `[Node]`; `xml.text(node)` -> `Text` (all text and CDATA below, comments and PIs left out); `xml.find_all(node, tag)` -> `[Node]` (document order, includes `node`); `xml.find_first(node, tag)` -> `Node?`; `xml.kids_named(node, tag)` -> `[Node]` (direct children only).
- Limits: nesting 100 deep, input 4,000,000 characters; over either is an error, not a fault. About 7 seconds for a 3.6 MB document with 70,000 elements.
- Not in v1: DTD, XPath, namespace resolution, other encodings, pretty printing, streaming.
