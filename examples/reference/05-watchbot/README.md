# Reference program 5: background service

`watchbot <config.toml> <state.json> <log file>`: checks a list of URLs every N seconds, posts to a webhook when a site
is down (after `fail_after` failures in a row) or back, writes a log and a daily summary, keeps its state in a JSON
file across restarts, stops cleanly on Ctrl-C / SIGTERM.

Proves a long-running service can be written in Hooah alone. Capabilities and plugins used:
- `http` (get, post, typed errors), `fs` (atomic state file), `time` (clock, sleep), `signal`, `io`, `json`
- `toml` (config, in `config.hua`), `log` (leveled lines, file sink), `dates` (UTC date and hour for the summary)

Files: `watchbot.hua`, `config.hua`, `tests.hua` (fake clock, `http.fake`, `fs.fake`, `signal.fake`: outages, blips,
recovery, restart, webhook down, corrupt state, stop request).
Test: `./hua.sh test examples/reference/05-watchbot/tests.hua`   Build: `./hua.sh build examples/reference/05-watchbot/watchbot.hua`
Also run once for real against a closed port (alerts, SIGINT stop).

GAPS: no time-zone data (summary hour is UTC; the `zones` plugin does not exist). `toml` and `dates` both declare the
variant `OutOfRange`, so one file cannot `use` both (hence `config.hua`). `http.fake` cannot change its answers over time or record posts, so tests build one fake per round.
