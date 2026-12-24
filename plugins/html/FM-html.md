# FM-html

`use html` reads, queries and writes HTML. It is pure: no capability, no file or network access. Read a page from `sys.files` or `sys.http` yourself and pass the text in.

- `html.parse(txt)` -> `html.Node fails html.Error`. The result is one wrapper `Element("", {}, kids)` holding the page's top-level nodes. Forgiving like a browser: tags and attribute names are lower-cased, entities are decoded (`&amp; &lt; &gt; &quot; &apos; &nbsp;` and numeric references `&#233;` / `&#xE9;`), `<p>` and `<li>` close themselves, stray end tags are dropped, `<script>`/`<style>` contents stay raw. `<!DOCTYPE>` and `<?...?>` are skipped.
- `html.Error`: `Unterminated(what, at)` (a tag, quote or comment that never ends; `at` is the character index) and `TooDeep(limit)` (nesting over 200).
- `html.Node` is `Element(tag, attrs {Text: Text}, kids [Node])`, `TextNode(txt)` or `Comment(txt)`. Build trees with these directly.
- `html.emit(node)` -> `Text` writes it back (attributes sorted, text and attribute values escaped, void tags like `br` without an end tag). `html.escape(txt)` escapes `& < > " '` (the apostrophe as `&#39;`), so the result is safe in text and in an attribute in double or single quotes (not in one without quotes).
- `html.find_all(node, tag)` -> `[Node]` (document order, includes `node` itself); `html.find_first(node, tag)` -> `Node?`; `html.attr(node, name)` -> `Text?`; `html.tag(node)` -> `Text?`; `html.kids(node)` -> `[Node]`; `html.text(node)` -> `Text` (all text, script and style left out).
- Not in v1: CSS selectors, named entities beyond the six above (left as written), character-set detection.
