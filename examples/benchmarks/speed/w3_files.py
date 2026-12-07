import sys

def main():
    with open(sys.argv[1], "r", encoding="utf-8") as f:
        raw = f.read()
    n = 0
    tot_lat = 0
    info_n = 0
    warn_n = 0
    err_n = 0
    for ln in raw.splitlines():
        t = ln.strip()
        if not t:
            continue
        parts = t.split("|")
        if len(parts) < 3:
            continue
        n += 1
        lvl = parts[1]
        if lvl == "INFO":
            info_n += 1
        elif lvl == "WARN":
            warn_n += 1
        elif lvl == "ERR":
            err_n += 1
        try:
            tot_lat += int(parts[2])
        except ValueError:
            pass
    print(f"{n} {tot_lat} {info_n} {warn_n} {err_n}")

if __name__ == "__main__":
    main()
