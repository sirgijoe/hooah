import sys

ivs = []
for line in sys.stdin:
    ps = line.split()
    if len(ps) >= 2:
        ivs.append([int(ps[0]), int(ps[1])])
ivs.sort()
merged = []
for lo, hi in ivs:
    if not merged or lo > merged[-1][1]:
        merged.append([lo, hi])
    elif hi > merged[-1][1]:
        merged[-1][1] = hi
for lo, hi in merged:
    print(f"{lo} {hi}")
