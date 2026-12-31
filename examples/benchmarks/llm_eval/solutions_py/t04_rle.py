import sys

def rle(line: str) -> str:
    if not line:
        return ""
    out = []
    cur, cnt = line[0], 1
    for ch in line[1:]:
        if ch == cur:
            cnt += 1
        else:
            out.append(f"{cnt}{cur}")
            cur, cnt = ch, 1
    out.append(f"{cnt}{cur}")
    return "".join(out)

for raw in sys.stdin:
    print(rle(raw.rstrip("\r\n")))
