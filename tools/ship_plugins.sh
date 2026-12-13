#!/bin/sh
# usage: sh tools/ship_plugins.sh <repo root> : re-pin every plugin under plugins/ and rewrite plugins/CHECKED.json (needs python3 for now)
cd "$1" || exit 1
for d in plugins/*/; do n=$(basename "$d"); ./hua.sh pin "plugins/$n" || exit 1; done
python3 -I - <<'PY'
import json,hashlib,glob,os
out={}
for pj in sorted(glob.glob('plugins/*/plugin.json')):
    t=open(pj).read(); m=json.loads(t)
    out[m['name']]={"version":m['version'],"manifest":"sha256:"+hashlib.sha256(t.replace("\r\n","\n").encode()).hexdigest()}
open('plugins/CHECKED.json','w').write(json.dumps({"format":1,"plugins":out},indent=2)+"\n")
PY
