# Reference program 3: small web app with storage

A notes service: `webapp <host:port> <notes.json>` serves an HTML page (with `?q=` search), a JSON API
(`GET/POST /api/notes`, `DELETE /api/notes/<id>`), keeps the notes on disk, logs each request, stops on Ctrl-C.

Proves a server program can be written in Hooah alone. Capabilities and plugins used:
- `net` (listen, accept, read, write on TCP), `signal`, `fs`, `rand`, `time`, `io`, `json` (typed request bodies)
- `html` (escape), `url` (query string), `uuid` (ids), `log` plugins

Files: `webapp.hua`, `tests.hua` (real HTTP bytes through `net.fake()`, client and server in one program, `fs.fake` storage).
Test: `./hua.sh test examples/reference/03-webapp/tests.hua`   Build: `./hua.sh build examples/reference/03-webapp/webapp.hua`
Also run once for real with curl (POST, GET, then SIGTERM).

GAPS: no `sqlite` plugin (the notes live in one JSON file behind `load_notes` / `save_notes`, the only two rules
a database would replace) and no HTTP-server plugin (the small HTTP parser here is the program's own, one connection at a time, no keep-alive, no TLS).
