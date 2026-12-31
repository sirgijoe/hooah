import csv, sys
from collections import defaultdict

totals = defaultdict(int)
reader = csv.reader(sys.stdin)
next(reader, None)
for row in reader:
    if len(row) >= 2:
        totals[row[0].strip()] += int(row[1].strip())
for cat, total in sorted(totals.items(), key=lambda kv: (-kv[1], kv[0])):
    print(f"{cat}:{total}")
