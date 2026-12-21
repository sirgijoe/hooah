How to reproduce plugins/zones/data/zones.bin
=============================================
plugins/zones/data/zones.bin was built from PyPI tzdata==2026.6 (IANA 2026f).
The tzdata zoneinfo directory is not checked into the repository; to fetch it and
verify or rebuild zones.bin:

1. Download and unpack tzdata==2026.6 into build/tzref:
   mkdir -p build/tzref
   python3 -m pip download --no-deps -d build/tzref tzdata==2026.6
   python3 -m zipfile -e build/tzref/tzdata-2026.6*.whl build/tzref

2. Run gen_zones.hua (use a relative path inside the repo root):
   sh hua.sh run plugins/zones/tools/gen_zones.hua -- build/tzref/tzdata/zoneinfo build/zones_check.bin 2026.6/2026f
   cmp -s plugins/zones/data/zones.bin build/zones_check.bin && echo "BYTE-IDENTICAL"
