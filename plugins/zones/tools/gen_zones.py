#!/usr/bin/env python3
"""Refresh script for the Hooah `zones` plugin: builds data/zones.bin from the PyPI `tzdata` package.

Usage (from the plugin folder; needs python3 and pip):
    python3 tools/gen_zones.py --version 2026.6            # downloads tzdata==2026.6 into a temp dir
    python3 tools/gen_zones.py --zoneinfo DIR              # DIR = an unpacked tzdata/zoneinfo folder (with its `zones` list beside it)
    python3 tools/gen_zones.py --version 2026.6 --check    # also verify every zone against Python's zoneinfo
Then run `./hua.sh pin plugins/zones` (or `sh tools/ship_plugins.sh <repo>`), then the tests.

Format of data/zones.bin (big endian) is described in FM-zones.md ("Data file").
"""
import argparse, os, struct, subprocess, sys, tempfile, zipfile, glob, datetime, bisect
import zoneinfo

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "data", "zones.bin")
MAX_T = 2**32 - 1
ABBR_W = 6


def parse_tzif(data):
    """Return (types[(off,isdst,abbr)], times[int], idx[int], footer str) from the 64-bit block."""
    assert data[:4] == b"TZif"
    ver = data[4:5]
    def hdr(p):
        return struct.unpack(">6l", data[p + 20:p + 44])
    isut, isstd, leap, timecnt, typecnt, charcnt = hdr(0)
    p = 44
    if ver == b"\0":
        raise SystemExit("version 1 file")
    p += timecnt * 4 + timecnt + typecnt * 6 + charcnt + leap * 8 + isstd + isut
    isut, isstd, leap, timecnt, typecnt, charcnt = hdr(p)
    p += 44
    times = list(struct.unpack(f">{timecnt}q", data[p:p + 8 * timecnt])); p += 8 * timecnt
    idx = list(data[p:p + timecnt]); p += timecnt
    raw = [struct.unpack(">lBB", data[p + 6 * i:p + 6 * i + 6]) for i in range(typecnt)]; p += 6 * typecnt
    chars = data[p:p + charcnt]; p += charcnt
    p += leap * 12 + isstd + isut
    footer = data[p:].strip(b"\n").decode()
    types = []
    for off, dst, ai in raw:
        e = chars.index(b"\0", ai)
        types.append((off, dst, chars[ai:e].decode()))
    return types, times, idx, footer


def parse_name(s, i):
    if s[i] == "<":
        j = s.index(">", i)
        return s[i + 1:j], j + 1
    j = i
    while j < len(s) and (s[j].isalpha()):
        j += 1
    return s[i:j], j


def parse_hms(s, i):
    """[+-]h[h][:mm[:ss]] -> seconds, new index"""
    sign = 1
    if s[i] in "+-":
        sign = -1 if s[i] == "-" else 1
        i += 1
    j = i
    while j < len(s) and (s[j].isdigit() or s[j] == ":"):
        j += 1
    parts = [int(x) for x in s[i:j].split(":")]
    while len(parts) < 3:
        parts.append(0)
    return sign * (parts[0] * 3600 + parts[1] * 60 + parts[2]), j


def parse_footer(f):
    """POSIX TZ string -> (std_name, std_off, dst_name, dst_off, start, end) with off = seconds EAST of UTC;
    start/end = (month, week, day, secs) or None when there is no daylight saving."""
    if not f:
        return None
    sn, i = parse_name(f, 0)
    so, i = parse_hms(f, i)
    so = -so
    if i >= len(f):
        return (sn, so, None, None, None, None)
    dn, i = parse_name(f, i)
    if i < len(f) and f[i] != ",":
        do, i = parse_hms(f, i)
        do = -do
    else:
        do = so + 3600
    rules = []
    for _ in range(2):
        assert f[i] == ",", f
        i += 1
        assert f[i] == "M", ("only Mm.w.d rules are supported", f)
        j = i + 1
        k = j
        while k < len(f) and f[k] not in ",/":
            k += 1
        m, w, d = [int(x) for x in f[j:k].split(".")]
        t = 7200
        i = k
        if i < len(f) and f[i] == "/":
            t, i = parse_hms(f, i + 1)
        rules.append((m, w, d, t))
    assert i == len(f), f
    return (sn, so, dn, do, rules[0], rules[1])


def build_record(name, tzdir, zi):
    with open(os.path.join(tzdir, name), "rb") as fh:
        types, times, idx, footer = parse_tzif(fh.read())
    ft = parse_footer(footer)
    # type in effect at 1970-01-01T00:00:00Z, as Python sees it
    z0 = zi(name)
    d0 = datetime.datetime.fromtimestamp(0, z0)
    init_key = (int(d0.utcoffset().total_seconds()), 1 if d0.dst() else 0, d0.tzname())
    keys = []  # distinct (off, dst, abbr) used, in first-use order
    def key_index(k):
        if k not in keys:
            keys.append(k)
        return keys.index(k)
    # find file type matching init_key (isdst from the file when offsets/abbr match)
    def filetype(off, abbr, want_dst=None):
        c = [t for t in types if t[0] == off and t[2] == abbr]
        if want_dst is not None:
            c2 = [t for t in c if t[1] == want_dst]
            c = c2 or c
        return c[0] if c else None
    init = filetype(init_key[0], init_key[2], init_key[1]) or init_key
    init_i = key_index(init)
    trans = []
    for t, ti in zip(times, idx):
        if t > 0 and t <= MAX_T:
            trans.append((t, key_index(types[ti])))
    foot = None
    if ft:
        s_t = filetype(ft[1], ft[0], 0)
        if ft[2] is None:
            s_t = s_t or (ft[1], 0, ft[0])
            foot = (key_index(s_t), None)
        else:
            d_t = filetype(ft[3], ft[2], 1) or (ft[3], 1, ft[2])  # a daylight type never used so far is not in the file
            s_t = s_t or (ft[1], 0, ft[0])
            foot = (key_index(s_t), key_index(d_t), ft[4], ft[5])
    # a footer without rules: after the last transition the last type stays (what zoneinfo does too)
    out = bytearray()
    assert len(keys) < 255
    out += struct.pack(">BBHB", len(keys), init_i, len(trans), 1 if (foot and foot[1] is not None) else 0)
    if foot and foot[1] is not None:
        out += struct.pack(">BB", foot[0], foot[1])
        for r in (foot[2], foot[3]):
            out += struct.pack(">BBBi", r[0], r[1], r[2], r[3])
    for off, dst, abbr in keys:
        b = abbr.encode()
        assert len(b) <= ABBR_W and all(32 < c < 127 for c in b), abbr
        out += struct.pack(">iB", off, (dst << 7) | len(b)) + b.ljust(ABBR_W, b"\0")
    for t, ti in trans:
        out += struct.pack(">IB", t, ti)
    return bytes(out)


def build(tzdir, zones, version):
    zi = zoneinfo.ZoneInfo
    recs, rec_index, names = [], {}, []
    for n in sorted(zones):
        if not os.path.isfile(os.path.join(tzdir, n)):
            continue
        try:
            r = build_record(n, tzdir, zi)
        except zoneinfo.ZoneInfoNotFoundError:
            continue
        if r not in rec_index:
            rec_index[r] = len(recs)
            recs.append(r)
        names.append((n, rec_index[r]))
    names.sort(key=lambda x: x[0].encode())
    ver = version.encode()
    head_len = 16 + 1 + len(ver)
    names_blob = bytearray()
    name_off = []
    for n, _ in names:
        name_off.append(len(names_blob))
        b = n.encode("ascii")
        names_blob += bytes([len(b)]) + b
    names_idx_off = head_len
    recs_idx_off = names_idx_off + 6 * len(names)
    blob_off = recs_idx_off + 4 * len(recs)
    rec_base = blob_off + len(names_blob)
    rec_off, p = [], rec_base
    for r in recs:
        rec_off.append(p); p += len(r)
    out = bytearray(b"HZ01")
    out += struct.pack(">HHII", len(names), len(recs), names_idx_off, recs_idx_off)
    out += bytes([len(ver)]) + ver
    for (n, ri), no in zip(names, name_off):
        out += struct.pack(">IH", blob_off + no, ri)
    for o in rec_off:
        out += struct.pack(">I", o)
    out += names_blob
    for r in recs:
        out += r
    return bytes(out), len(names), len(recs)


# ---- reference decoder (pure Python, same rules as the Hooah code) used by --check -------------------------

def ref_decode(blob):
    u16 = lambda p: struct.unpack(">H", blob[p:p + 2])[0]
    u32 = lambda p: struct.unpack(">I", blob[p:p + 4])[0]
    nn, nr, nio, rio = u16(4), u16(6), u32(8), u32(12)
    zones = {}
    for i in range(nn):
        no, ri = u32(nio + 6 * i), u16(nio + 6 * i + 4)
        ln = blob[no]
        zones[blob[no + 1:no + 1 + ln].decode()] = u32(rio + 4 * ri)
    return zones


def days_from_civil(y, m, d):
    return datetime.date(y, m, d).toordinal() - 719163


def rule_secs(y, rule, off):
    m, w, d, t = rule
    d0 = days_from_civil(y, m, 1)
    dow1 = (d0 + 4) % 7
    day = d0 + (d - dow1) % 7 + (w - 1) * 7
    dim = (days_from_civil(y + (m == 12), m % 12 + 1, 1)) - d0
    while day >= d0 + dim:
        day -= 7
    return day * 86400 + t - off


def ref_lookup(blob, rec, t):
    u32 = lambda p: struct.unpack(">I", blob[p:p + 4])[0]
    nt, init, ntr, hasf = blob[rec], blob[rec + 1], struct.unpack(">H", blob[rec + 2:rec + 4])[0], blob[rec + 4]
    p = rec + 5
    foot = None
    if hasf:
        st, dt = blob[p], blob[p + 1]
        r1 = struct.unpack(">BBBi", blob[p + 2:p + 9]); r2 = struct.unpack(">BBBi", blob[p + 9:p + 16])
        foot = (st, dt, r1, r2); p += 16
    types = []
    for i in range(nt):
        off = struct.unpack(">i", blob[p:p + 4])[0]; b = blob[p + 4]
        types.append((off, b >> 7, blob[p + 5:p + 5 + (b & 127)].decode())); p += 4 + 1 + ABBR_W
    tr = [(u32(p + 5 * i), blob[p + 5 * i + 4]) for i in range(ntr)]
    def footer_type():
        so, do = types[foot[0]][0], types[foot[1]][0]
        y = datetime.date.fromordinal((t + so) // 86400 + 719163).year
        s, e = rule_secs(y, foot[2], so), rule_secs(y, foot[3], do)
        dst = (s <= t < e) if s < e else (t >= s or t < e)
        return foot[1] if dst else foot[0]
    if ntr == 0:
        return types[footer_type() if foot else init]
    if t < tr[0][0]:
        return types[init]
    i = bisect.bisect_right([x[0] for x in tr], t) - 1
    if i == ntr - 1 and foot:
        return types[footer_type()]
    return types[tr[i][1]]


def check(blob, tzdir):
    zones = ref_decode(blob)
    bad = total = 0
    lo, hi = 0, int(datetime.datetime(2045, 1, 1).timestamp()) if False else 2366841600
    seen = set()
    for name, rec in zones.items():
        if rec in seen:  # links share one record: compare it once
            continue
        seen.add(rec)
        z = zoneinfo.ZoneInfo(name)
        # every day boundary-ish sample plus every real transition found by scanning
        t = 0
        prev = None
        pts = []
        while t < hi:
            d = datetime.datetime.fromtimestamp(t, z)
            k = (d.utcoffset(), d.dst(), d.tzname())
            if prev is not None and k != prev:
                lo_, hi_ = t - 2 * 86400 - 7, t
                while hi_ - lo_ > 1:
                    mid = (lo_ + hi_) // 2
                    dm = datetime.datetime.fromtimestamp(mid, z)
                    if (dm.utcoffset(), dm.dst(), dm.tzname()) == prev:
                        lo_ = mid
                    else:
                        hi_ = mid
                pts += [hi_ - 1, hi_, hi_ + 1]
            prev = k
            pts.append(t)
            t += 2 * 86400 + 7
        for t in pts:
            d = datetime.datetime.fromtimestamp(t, z)
            r = ref_lookup(blob, rec, t)
            total += 1
            if (r[0], r[1], r[2]) != (int(d.utcoffset().total_seconds()), 1 if d.dst() else 0, d.tzname()):
                bad += 1
                if bad < 20:
                    print("MISMATCH", name, t, r, d.utcoffset(), d.dst(), d.tzname())
    print(f"check: {len(zones)} names ({len(seen)} distinct records), {total} instants 1970..2045 compared with zoneinfo, {bad} mismatches")
    return bad == 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version")
    ap.add_argument("--zoneinfo")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    tmp = tempfile.mkdtemp(prefix="tzdata_")
    if a.zoneinfo:
        tzdir = os.path.abspath(a.zoneinfo)
        version = None
    else:
        spec = "tzdata==" + a.version if a.version else "tzdata"
        subprocess.check_call([sys.executable, "-m", "pip", "download", "--no-deps", "-d", tmp, spec])
        whl = glob.glob(os.path.join(tmp, "tzdata-*.whl"))[0]
        zipfile.ZipFile(whl).extractall(os.path.join(tmp, "x"))
        tzdir = os.path.join(tmp, "x", "tzdata", "zoneinfo")
        version = os.path.basename(whl).split("-")[1]
        version += "/" + open(os.path.join(tzdir, "tzdata.zi")).readline().split()[-1]  # package version / IANA release
    zones = [l.strip() for l in open(os.path.join(tzdir, "..", "zones")) if l.strip()]
    if version is None:
        version = open(os.path.join(tzdir, "tzdata.zi")).readline().split()[-1]
    zoneinfo.reset_tzpath([tzdir])
    blob, nn, nr = build(tzdir, zones, version)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "wb") as fh:
        fh.write(blob)
    print(f"zoneinfo folder: {tzdir}")
    print(f"tzdata {version}: {nn} names, {nr} distinct records, {len(blob)} bytes -> {a.out}")
    if a.check and not check(blob, tzdir):
        sys.exit(1)


if __name__ == "__main__":
    main()
