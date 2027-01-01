#!/bin/sh
# Fails when .github/workflows/ci.yml runs something the local check does not: every command line of its `run` steps is compared
# whole, with its flags and environment variables, against tools/ci_cover.txt (which says where the same thing runs here).
# Usage: sh tools/ci_cover.sh [--list]     --list prints the lines it finds in ci.yml and stops
# Exit 0 covered, 1 not, 2 cannot tell. CI_COVER_ROOT names another tree (tools/test_ci_cover.sh uses it).
ROOT=${CI_COVER_ROOT:-$(cd "$(dirname "$0")/.." && pwd)}; cd "$ROOT" || exit 2
Y=.github/workflows/ci.yml; MAP=tools/ci_cover.txt
[ -f $Y ] && [ -f $MAP ] || { echo "ci_cover: missing $Y or $MAP"; exit 2; }
export LC_ALL=C
T=$(mktemp -d "${TMPDIR:-/tmp}/ci_cover.XXXXXX") || exit 2; trap 'rm -rf "$T"' EXIT
# one line per command of a `run`, as `NAME=value command` when an `env` of its step, job or workflow is set; also the systems and groups
tr -d '\r' <$Y | awk '
  function ind(s) { match(s, /^ */); return RLENGTH }
  function flush(  i) { for (i = 1; i <= nc; i++) print wenv jenv senv cmd[i]; nc = 0; senv = "" }
  { n = ind($0); body = substr($0, n + 1) }
  body == "" { next }
  inrun && n > runind { if (body !~ /^#/) cmd[++nc] = body; next }
  { inrun = 0 }
  body ~ /^#/ { next }
  inenv && n > envind { v = body; sub(/ +#.*$/, "", v); sub(/: */, "=", v); gsub(/"/, "", v); if (envind == 0) wenv = wenv v " "; else if (envind <= 4) jenv = jenv v " "; else senv = senv v " "; next }
  { inenv = 0 }
  n == 2 { flush(); jenv = "" }
  body ~ /^- / { flush(); n += 2; body = substr(body, 3) }
  body ~ /^env: *$/ { inenv = 1; envind = n; next }
  body ~ /^(runs-on|os|group): / { sub(/ +#.*$/, "", body); print body; next }
  body ~ /^run: *[|>]/ { inrun = 1; runind = n; next }
  body ~ /^run: / { sub(/^run: */, "", body); cmd[++nc] = body; next }
  body ~ /^(shell|working-directory|continue-on-error|container|services|env):/ { print "unknown to ci_cover.sh: " body }
  END { flush() }' | sort -u >"$T/want"
[ -s "$T/want" ] || { echo "ci_cover: no commands found in $Y"; exit 2; }
if [ "$1" = --list ]; then cat "$T/want"; exit 0; fi
bad=0
tr -d '\r' <$MAP | grep -v '^#' | grep ' => ' >"$T/map"
awk -F ' => ' '{ print $1 }' "$T/map" | sort -u >"$T/known"
comm -23 "$T/want" "$T/known" >"$T/new"; comm -13 "$T/want" "$T/known" >"$T/old"
[ -s "$T/new" ] && { sed 's/^/NOT CHECKED here, ci.yml runs: /' "$T/new"; bad=1; }
[ -s "$T/old" ] && { sed 's/^/in tools\/ci_cover.txt, but ci.yml no longer runs: /' "$T/old"; bad=1; }
while IFS= read -r l; do
  text=${l##* => }; rest=${l% => *}; file=${rest##* => }
  grep -qF -- "$text" "$file" 2>/dev/null || { echo "NOT CHECKED here: $file no longer has \`$text\`, which stands for ci.yml's \`${rest% => *}\`"; bad=1; }
done <"$T/map"
[ $bad -eq 0 ] && echo "ci_cover: ok ($(grep -c . "$T/want") lines of ci.yml)"
exit $bad
