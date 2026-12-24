# FM-zones

`use zones` converts between UTC instants and local civil time in IANA time zones (`America/New_York`, `Asia/Kolkata`, `Australia/Lord_Howe`). It is pure: no capability, no file or clock access. It requires `dates` (`dates 0.1.0`); instants are UTC milliseconds since 1970-01-01T00:00:00Z, the same as `dates.to_ms` / `dates.from_ms`. The tz data is the PyPI `tzdata` package, pinned by version (`zones.version()` is `"2026.6/2026f"`: package version / IANA release), in the plugin data file `data/zones.bin` (about 86 KB, 598 names).

- `zones.zone(name)` -> `Zone fails Error`. Exact IANA spelling, case matters; links (`US/Eastern`, `Asia/Calcutta`) work. An unknown name is `Fail(zones.UnknownZone(name))`. `Zone` has `.name Text` (and `.rec Int`, an internal table position). A `Zone` built by hand is looked up by its name each time it is used, so `zones.Zone("UTC", 0)` is UTC; with a name that is no zone, `zones.at` and `zones.offset_at` fault (R804, in `_no_zone_with_this_name`) and `zones.resolve` gives `Fail(zones.UnknownZone(name))`. Keep the zone from `zones.zone(name)?`: it is found at once.
- `zones.names()` -> `[Text]`, every name, sorted. `zones.version()` -> `Text`.
- `zones.at(z, ms)` -> `zones.LocalTime(year, month, day, hour, minute, second, offset_sec, abbr, is_dst)`. `offset_sec` is seconds east of UTC (`-18000` for EST; a few old offsets have seconds, e.g. Monrovia `-2670` in 1970); `abbr` is the zone's abbreviation (`EST`, `IST`, or a number like `+0545`, `-03`); `is_dst` is tzdata's daylight flag (Europe/Dublin counts winter `GMT` as daylight time, as tzdata does). The sub-second part of `ms` is dropped, rounding down.
- `zones.offset_at(z, ms)` -> offset seconds only.
- `zones.to_datetime(lt)` -> `dates.DateTime` (offset in whole minutes, rounded down). `dates.to_ms` of it gives back the instant, except for offsets with seconds.
- `zones.resolve(z, year, month, day, hour, minute, second)` -> `zones.Resolved fails zones.Error`. A bad field is `Fail(zones.BadLocalTime(what))` with `what` `"month"`, `"day"`, `"hour"`, `"minute"` or `"second"`. The answer is one of:
  - `zones.Unique(ms)`: one instant (the normal case).
  - `zones.Ambiguous(first_ms, second_ms)`: the clocks went back and the reading happens twice (New York 2026-11-01 01:30); `first_ms` is the earlier instant (daylight time), `second_ms` the later.
  - `zones.Gap(transition_ms, offset_before, offset_after)`: the clocks jumped and the reading never happens (New York 2026-03-08 02:30); `transition_ms` is the instant of the jump, the offsets are seconds east of UTC before and after. A caller picks its own rule: shift forward by `offset_after - offset_before`, or reject. The plugin never picks for you.
- `zones.Error` is `UnknownZone(name Text)` or `BadLocalTime(what Text)`.

```
z = zones.zone("America/New_York")?
lt = zones.at(z, sys.clock.now_ms)
r = zones.resolve(z, 2026, 3, 8, 2, 30, 0)?
when r
    zones.Unique(ms) => ...
    zones.Ambiguous(a, b) => ...
    zones.Gap(t, before, after) => ...
end
```

## Limits

- Valid range: every offset change from 1970-01-01 on is in the table (checked against Python's `zoneinfo`, which reads the same tzdata: 4.5 million instants from 1970 to 2045 for all 598 names, no differences; and 598 names by edges and gaps through Hooah). For years after the last change in the table the zone's POSIX TZ rule (the footer of the compiled tz file, such as `EST5EDT,M3.2.0,M11.1.0`) is evaluated, so 2038, 2100 and 2500 follow the current law of the zone; whatever a government changes later is not known. A zone whose footer has no rule keeps its last offset.
- Instants before 1970-01-01 are answered with the zone as it was on 1970-01-01 (the table has no earlier history, no local mean time). Do not use it for dates before 1970.
- Leap seconds do not exist here (`second` is 0..59, as in `dates`).
- `resolve` looks at the offsets one day before and after the reading: two offset changes within 48 hours of each other are not told apart. No real zone does this today.
- Only whole names: no `EST` or `CST` style abbreviations as zones, no case folding, no guessing.
- Negative DST (Europe/Dublin: winter GMT has the daylight flag, tzdata "main" form) is carried through as tzdata writes it.

## Data file and refresh

`data/zones.bin` is binary, big endian, produced by `tools/gen_zones.py` (python3 and pip only). It is read by the plugin as `zones_data.ZONES_BIN`. Layout:

- Header: `"HZ01"`, u16 name count, u16 record count, u32 offset of the name index, u32 offset of the record index, then a length byte and the version text.
- Name index: per name (sorted by bytes) u32 offset of the name (length byte + ASCII) and u16 record number. Links share a record, so there are fewer records than names.
- Record index: u32 offset per record. Record: u8 type count, u8 type in effect at 1970-01-01, u16 change count, u8 rule flag; if the flag is 1: u8 standard type, u8 daylight type, then two rules (u8 month, u8 week 1..5 with 5 = last, u8 weekday 0 = Sunday, i32 seconds after local midnight; start rule then end rule); then the types (i32 offset, a byte holding the daylight flag in bit 7 and the abbreviation length, 6 abbreviation bytes) and the changes (u32 UTC seconds, u8 type), sorted. Instant lookup is a binary search; after the last change the rule decides if the rule flag is 1, else the last change's type stays.

To refresh when tzdata changes (a few times a year):

1. `cd plugins/zones && python3 tools/gen_zones.py --version <new tzdata version> --check` (downloads the package with `pip download --no-deps`, rebuilds `data/zones.bin`, compares every distinct zone with `zoneinfo` from 1970 to 2045 and prints the number of differences; `--zoneinfo DIR` uses an unpacked folder instead). It prints the zoneinfo folder it used.
2. `python3 tools/gen_tests.py --zoneinfo <that folder>` rewrites `tests/compare.hua` (49 zones, tables from `zoneinfo`; `--full --out /tmp/x.hua` makes a table for every name to run once by hand).
3. Update the version text and the name count in `zones.hua` and `tests/all.hua` (`version()`, `names().len`) and any hand-written example a law change affected, bump the plugin `version`, run `./hua.sh pin plugins/zones` and `sh tools/ship_plugins.sh <repo>`, then `HUA_PLUGIN_ROOT=$PWD/plugins ./hua.sh test plugins/zones/tests/all.hua` (and `compare.hua`).
