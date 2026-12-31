import sys

cfg = {}
for line in sys.stdin:
    tr = line.strip()
    if not tr or tr.startswith("#"):
        continue
    if "=" in tr:
        k, v = tr.split("=", 1)
        cfg[k.strip()] = v.strip()
for k in sorted(cfg):
    print(f"{k}={cfg[k]}")
