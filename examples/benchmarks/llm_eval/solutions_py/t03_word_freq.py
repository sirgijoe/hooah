import re, sys
from collections import Counter

words = re.findall(r"[a-z0-9]+", sys.stdin.read().lower())
counts = Counter(words)
top = sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))[:3]
for w, c in top:
    print(f"{w} {c}")
