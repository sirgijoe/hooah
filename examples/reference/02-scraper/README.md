# Reference program 2: web scraper and report builder

`scraper <site url> <output folder>`: reads a shop's index page, follows every `/item/N` link, reads name and price
out of the HTML, writes `items.csv`, `items.json` and `report.html` (a Markdown report turned into HTML).

Proves fetch, parse, transform and write works in one Hooah program. Capabilities and plugins used:
- `http` (typed `http.Error`, status handling), `fs`, `time` (report date), `io`, `csv`, `json`
- `html` plugin (parse, find_all, attr, text, escape), `markdown` plugin (to_html, title), `dates` plugin

Files: `scraper.hua`, `tests.hua` (a whole fake shop on `http.fake`: good pages, a bad price, a missing page, a site that is down).
Test: `./hua.sh test examples/reference/02-scraper/tests.hua`   Build: `./hua.sh build examples/reference/02-scraper/scraper.hua`
Also run once for real against a local `python3 -m http.server` (needs curl for `sys.http` on Linux).

No gaps found. Pages are read with `html.find_all` and attributes; there are no CSS selectors (by design, see FM-html).
