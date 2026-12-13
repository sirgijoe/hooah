# 06 Data cleaning and reports

A whole program in Hooah: read a messy sales CSV, clean it, report on it.

Proves these capabilities work together with no second language:
- `fs` (read the CSV, write the report; tests use `fs.fake`), `sys.args`
- `csv.parse`, sets (exact-duplicate detection), maps (`m[k] += x`), `xs.any(rule)`, sorting keys
- the `dates` plugin (`parse_date`, `format_date`, `weekday_name`) and `math.sqrt` (standard deviation)
- typed errors: a bad row is `fails Text` and is listed with its line number, never a crash

Run: `./hua.sh run examples/reference/06-data-report/data_report.hua -- examples/reference/06-data-report/sales.csv /tmp/report.txt`
Test: `./hua.sh test examples/reference/06-data-report/data_report.hua` (the `>>` examples, including a full fake-file run)

Gaps: none found. Dates have no time zones (plugin limit, not needed here).
