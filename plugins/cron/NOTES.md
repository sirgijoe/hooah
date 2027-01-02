# cron plugin notes

## Why this is a plugin
- **Reason:** Parsing 5-field cron expressions (lists, ranges, steps, named months/weekdays, `@daily` aliases) and computing UTC next/previous fire times with Gregorian leap years and the Vixie `dom OR dow` rule cannot be written in a few lines of core Hooah. It has `needs: []` and operates purely on Unix timestamps.

## Design & assumptions
- **Variant names:** Prefixed with `Cr` (`CrSyntax`, `CrOutOfRange`, `CrNoMatch`, `CrMisuse`) to avoid clashes across modules.
- **Timezone:** All calculations are in UTC.
- **`dom` OR `dow` rule:** When neither day-of-month nor day-of-week begins with `*`, a day matches if EITHER `dom` OR `dow` matches; if one begins with `*` (also `*/2`), BOTH must match (standard Vixie cron behavior).
- **Bounded search:** Day search is bounded to 3660 days (~10 years, covering 4-year leap cycles and 8-year leap-skip boundaries); impossible schedules like `0 0 31 2 *` return `Fail(CrNoMatch(...))`.
