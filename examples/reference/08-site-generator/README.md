# 08 Static site generator

Markdown pages plus a template become a linked HTML site, written entirely in Hooah.

Proves these capabilities work together:
- the `markdown` plugin (`front_matter`, `body`, `to_html`, `title`) and the `html` plugin (`escape`, `parse`, `find_all`, `attr`)
- a local module (`template.hua`: `{{name}}` replacement with typed errors for unknown names or an unclosed `{{`)
- `fs` (`list`, `read`, `make_dir`, `write`; tests use `fs.fake`), `path`, `keep(rule)`, `sorted(.field)`, sets
- a link checker: the built pages are parsed back with `html.parse` and every relative link must be a built page

Run: `./hua.sh run examples/reference/08-site-generator/site.hua -- examples/reference/08-site-generator /tmp/site_out`
(prints one broken link on purpose: `glazes.html` links to `missing.html`)
Test: `./hua.sh test examples/reference/08-site-generator/site.hua` (includes the template module's examples)

Gaps: none. Markdown limits (no tables, no reference links) come from the plugin.
