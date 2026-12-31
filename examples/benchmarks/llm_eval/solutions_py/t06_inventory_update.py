import sys
from collections import defaultdict

stock = defaultdict(int)
for line in sys.stdin:
    parts = line.split()
    if not parts:
        continue
    cmd = parts[0]
    if cmd == "ADD" and len(parts) >= 3:
        stock[parts[1]] += int(parts[2])
    elif cmd == "SELL" and len(parts) >= 3:
        q = int(parts[2])
        if stock[parts[1]] >= q:
            stock[parts[1]] -= q
    elif cmd == "SHOW":
        for k in sorted(stock):
            if stock[k] > 0:
                print(f"{k}:{stock[k]}")
