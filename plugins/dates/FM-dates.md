# FM-dates

`use dates` works with calendar dates and times of day. It is pure: no capability, no file, clock or network access (get "now" from `sys.clock.now_ms` and call `dates.from_ms(ms, 0)`).

**Limit: there is no time-zone database.** A `DateTime` carries a fixed offset from UTC in minutes. Named zones (`America/Detroit`), daylight-saving rules and leap seconds are not known; seconds are 0..59. The calendar is proleptic Gregorian for every year, including years before 1 (`Date(0, 1, 1)` is valid when built directly).

- `dates.Date(year, month, day)`, `dates.DateTime(date, hour, minute, second, offset_min)`. Build them directly; constructing does not validate (`parse_*` does).
- `dates.Error`: `BadFormat(text)` (shape is wrong) and `OutOfRange(what)` (`"month"`, `"day"`, `"hour"`, `"minute"`, `"second"`, `"offset"`).
- `parse_date(txt)` -> `Date fails Error`: `YYYY-MM-DD` only (4+2+2 digits), month, day and leap years checked.
- `parse_datetime(txt)` -> `DateTime fails Error`: date, then `T` or a space, then `HH:MM` or `HH:MM:SS`, then `Z`, `+HH:MM`, `-HH:MM`, `+HHMM` or `+HH`. No offset means UTC. Fractions of a second are rejected.
- `format_date(d)` -> `YYYY-MM-DD`; `format_datetime(dt)` -> `YYYY-MM-DDTHH:MM:SS` plus `Z` or `+HH:MM`.
- `format(dt, pattern)`: tokens `YYYY` `MM` `DD` `HH` `mm` `ss` `ddd` (Mon..Sun) `MMM` (Jan..Dec) `ZZ` (`Z` or `+05:30`); every other character is copied. Tokens are case-sensitive; there is no escape, so a literal `DD` cannot be written.
- `is_leap(year)`, `days_in_month(year, month)` (0 for a bad month).
- `to_days(d)` -> days since 1970-01-01 (negative before); `from_days(n)` -> `Date`. `to_days` does not validate its input.
- `add_days(d, n)`, `add_months(d, n)` (day clamped to the end of a shorter month: Jan 31 + 1 month = Feb 28 or 29), `add_years(d, n)` (Feb 29 -> Feb 28 in a non-leap year). `n` may be negative.
- `diff_days(a, b)` -> b minus a. `compare(a, b)` -> -1, 0 or 1.
- `weekday(d)` -> 0 Monday .. 6 Sunday; `weekday_name(d)`; `day_of_year(d)` -> 1..366.
- `to_ms(dt)` -> UTC milliseconds since 1970-01-01T00:00:00Z (the offset is applied); `from_ms(ms, offset_min)` -> `DateTime` shown at that offset (sub-second part dropped, rounding down); `at_midnight(d)` -> `DateTime` at 00:00:00 UTC.
- Not in v0.1: time zones, DST, week numbers, fractional seconds, parsing by pattern, durations beyond whole days.
