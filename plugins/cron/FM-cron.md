# FM-cron

`use cron` is a pure-Hooah 5-field cron expression parser and UTC schedule calculator. It requires no capabilities (`needs: []`) and operates purely on Unix timestamps (`Int` seconds, UTC). It supports lists, ranges, steps, named months (`JAN`..`DEC`) and weekdays (`SUN`..`SAT`, `0` and `7` = Sunday), `@yearly`/`@annually`/`@monthly`/`@weekly`/`@daily`/`@midnight`/`@hourly` aliases, Gregorian leap years, and the Vixie cron day-of-month OR day-of-week rule.

- **Types:**
  - `Error`:
    - `CrSyntax(why Text)` — wrong field count (not 5), unknown `@` alias, empty field/list item, malformed range/step, or invalid token.
    - `CrOutOfRange(why Text)` — field value outside bounds (`0..59` min, `0..23` hour, `1..31` dom, `1..12` month, `0..7` dow), non-positive step, or range start > end.
    - `CrNoMatch(why Text)` — no matching UTC date found within 3660 days (~10 years), e.g. `0 0 31 2 *`.
    - `CrMisuse(why Text)` — `next_n` count outside `1..10000`.
  - `Schedule`: parsed cron schedule (`source Text`, `minutes [Bool]`, `hours [Bool]`, `doms [Bool]`, `months [Bool]`, `dows [Bool]`, `dom_wild Bool`, `dow_wild Bool`).

- **Rules:**
  - `parse(expr Text) Schedule fails Error` — parses a 5-field cron expression or `@` alias.
  - `next(s Schedule, after_ts Int) Int fails Error` — returns the next matching UTC timestamp strictly after `after_ts`.
  - `prev(s Schedule, before_ts Int) Int fails Error` — returns the previous matching UTC timestamp strictly before `before_ts`.
  - `next_n(s Schedule, after_ts Int, n Int) [Int] fails Error` — returns the next `n` (`1..10000`) matching UTC timestamps after `after_ts`.
  - `matches(s Schedule, ts Int) Bool` — `true` if `ts` is on second `0` of a matching UTC minute.
  - `describe(s Schedule) Text` — the 5 fields as written (names, leading zeros, steps kept) joined by single spaces; an `@` alias is expanded (`"@daily"` gives `0 0 * * *`, `"  0   0 * *  SUN "` gives `0 0 * * SUN`).
  - `error_text(e Error) Text` — formats any `cron.Error` as a one-line string.

- **Not supported:** 6-field seconds cron, `L`/`W`/`#` modifiers, IANA timezones (UTC only), running background jobs.

- **Common mistakes:**
  - Expecting `0 0 15 * FRI` to mean "Friday the 15th only" (in Vixie cron, when both `dom` and `dow` are non-`*`, a day matches if **either** `dom` **or** `dow` matches).
  - Passing a 6-field expression with seconds (returns `CrSyntax`).
  - Passing timestamps in milliseconds instead of Unix seconds.
  - Calling `matches(s, ts)` with a non-zero `ts % 60` (always returns `false` because cron resolution is minutes).

### Examples

1. Basic schedule and `next_n`:
```
use cron

rule next_runs() [Int] fails cron.Error
    s = cron.parse("*/15 9-17 * * MON-FRI")?
    cron.next_n(s, 1797206400, 3)
end

>> next_runs().or([]).len == 3
>> next_runs().or([])[0] == 1797238800
```

2. Error handling:
```
use cron

rule check_expr(expr Text) Text
    when cron.parse(expr)
        Fail(e) => cron.error_text(e)
        Pass(s) =>
            when cron.next(s, 1700000000)
                Fail(e2) => cron.error_text(e2)
                Pass(ts) => f"next={ts}"
            end
    end
end

>> check_expr("60 * * * *") == "out of range: value 60 outside 0..59"
>> check_expr("0 0 31 2 *") == "no match: no matching date found within 10 years for `0 0 31 2 *`"
>> check_expr("@daily") == "next=1700006400"
```

3. Leap year `prev` and `matches`:
```
use cron

rule prev_and_match() Text
    s = cron.parse("0 0 29 2 *").or(cron.Schedule("", [], [], [], [], [], true, true))
    p = cron.prev(s, 1835395200).or(0)
    ok = cron.matches(s, p)
    f"{p}:{ok}"
end

>> prev_and_match() == "1709164800:true"
```

4. Day-of-month OR day-of-week rule:
```
use cron

rule dom_or_dow() Text
    s = cron.parse("0 0 15 * FRI").or(cron.Schedule("", [], [], [], [], [], true, true))
    t1 = cron.next(s, 1797206400).or(0)
    t2 = cron.next(s, t1).or(0)
    f"{t1}:{t2}"
end

>> dom_or_dow() == "1797292800:1797552000"
```
