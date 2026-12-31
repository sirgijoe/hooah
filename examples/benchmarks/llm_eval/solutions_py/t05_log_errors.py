import re, sys
from collections import Counter

counts = Counter()
for line in sys.stdin:
    m = re.search(r"ERROR ([A-Z0-9]+):", line)
    if m:
        counts[m.group(1)] += 1
for code in sorted(counts):
    print(f"{code}={counts[code]}")
