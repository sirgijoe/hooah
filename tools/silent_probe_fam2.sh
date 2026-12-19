#!/bin/sh
# Silent-accept probe runner (see docs/AUDIT-silent-ignore.md section 2, docs/SILENT-PROBE-RESULTS.md).
#   run:      sh tools/silent_probe_fam2.sh [options] <hua-root> <seed-dir>
#   summary:  sh tools/silent_probe_fam2.sh --summary [--allow file] <work-dir>...   (several work dirs are added together)
# <hua-root> is a built Hooah tree (bin/hua + hua.sh); use a build of a COMMITTED revision, not a tree somebody is editing.
# Options: --work DIR (default /tmp/silent_probe_fam2; the state lives there, so a run cut off by --budget continues when started again)
#   --jobs N (4)  --chunk N lines per job (40)  --budget SECONDS before no new job starts (140)  --skip "a.hua b.hua" (never mutated)
#   --stress "assets.hua" (only checked and timed, default none)  --root2 DIR (second compiler: accepted mutants are re-checked, column alt)
# Needs: POSIX sh, awk, cp, date. The generator itself is tools/silent_probe_fam2.hua (built once into <work>/probe).
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=/tmp/silent_probe_fam2; JOBS=4; CHUNK=40; BUDGET=140; SKIP=""; STRESS=""; ROOT2=""; ALLOW="$HERE/silent_probe_fam2.allow"; SUMMARY=0
while [ $# -gt 0 ]; do
  case "$1" in
    --work) WORK=$2; shift 2 ;; --jobs) JOBS=$2; shift 2 ;; --chunk) CHUNK=$2; shift 2 ;; --budget) BUDGET=$2; shift 2 ;;
    --skip) SKIP=$2; shift 2 ;; --stress) STRESS=$2; shift 2 ;; --root2) ROOT2=$2; shift 2 ;; --allow) ALLOW=$2; shift 2 ;;
    --summary) SUMMARY=1; shift ;; --*) echo "silent_probe_fam2.sh: unknown option $1" >&2; exit 2 ;; *) break ;;
  esac
done

summary() {
  :
  cat $(for d in "$@"; do ls "$d"/out/*.tsv 2>/dev/null; done) | awk -F'\t' -v allow="$ALLOW" '
  BEGIN {
    while ((getline l < allow) > 0) { if (l ~ /^#/ || l ~ /^[ \t]*$/) continue; n = split(l, p, "\t"); na++; af[na] = p[1]; ar[na] = p[2]; why[na] = p[3] }
  }
  $1 == "BASE" { nb++; next }
  {
    fam = $2; cls = $1; tot[fam]++; T++; cnt[fam, cls]++
    ok = 0; wi = 0
    if (cls == "SILENT") { for (i = 1; i <= na; i++) if ((af[i] == "*" || af[i] == fam) && $11 ~ ar[i]) { ok = 1; wi = i; break } }
    if (cls == "SILENT" && ok) { allowed[fam]++; use[wi]++ }
    if (cls == "SILENT" && !ok) { silent[fam]++; lst[++nl] = fam "\t" $3 ":" $4 "\t" $11 "\t" ($8 == "REJ" ? "alt=REJ" : "") }
    if (cls == "ERR" || cls == "WARN") { if ($6 == "yes") A[fam]++; else { D[fam]++; dl[++nd] = fam "\t" $3 ":" $4 "\t" $11 "\t" $10; m = $10; sub(/^[^ ]*: line [0-9]+: /, "", m); gsub(/`[^`]*`/, "`_`", m); tpl[m]++ } }
    if (cls == "CHANGED") C[fam]++
    if (cls == "SILENT" && ok) C[fam]++
    if (cls == "ERR") { e = ($5 > 1 ? $5 - 1 : 0); ne[fam]++; NE++; ex[fam] += e; EX += e; if (e > mx[fam]) mx[fam] = e; if (e > MX) MX = e; if ($6 == "yes") loc[fam]++; else LOCN++
       if (e > 0) casc[fam]++ ; if ($9 != "none") { rp[fam]++; RP++; rr[fam, $9]++; RR[$9]++ } }
    if ($8 == "REJ") altrej[fam]++
    if ($8 == "ok") altok[fam]++
  }
  END {
    printf "mutants %d  (probes of %d seed chunks)\n\n", T, nb
    printf "%-15s %6s %6s %6s %8s %6s %6s | %5s %5s %5s %5s\n", "family", "total", "ERR", "WARN", "CHANGED", "SILraw", "SILaft", "A", "B", "C", "D?"
    for (f in tot) {
      sraw = cnt[f, "SILENT"] + 0
      printf "%-15s %6d %6d %6d %8d %6d %6d | %5d %5d %5d %5d\n", f, tot[f], cnt[f, "ERR"], cnt[f, "WARN"], cnt[f, "CHANGED"], sraw, silent[f] + 0, A[f], silent[f] + 0, C[f], D[f]
      TA += A[f]; TB += silent[f]; TC += C[f]; TD += D[f]; TE += cnt[f, "ERR"]; TW += cnt[f, "WARN"]; TCH += cnt[f, "CHANGED"]; TS += sraw
    }
    printf "%-15s %6d %6d %6d %8d %6d %6d | %5d %5d %5d %5d\n", "ALL", T, TE, TW, TCH, TS, TB, TA, TB, TC, TD
    print "\nA = rejected or warned and the diagnostic names the mutated line; B = SILENT after the allowlist (compiler defect candidates);"
    print "C = valid variation (CHANGED by test, or SILENT but allowlisted as equivalent); D? = diagnostic does not name the mutated line (needs a human look)."
    print "\nAllowlist use (entry: hits)"
    for (i = 1; i <= na; i++) printf "  %s %s : %d  (%s)\n", af[i], ar[i], use[i] + 0, why[i]
    print "\nDiagnostic quality over rejected mutants (ERR rows only)"
    printf "%-15s %6s %12s %10s %10s %8s %8s\n", "family", "n", "names_line%", "cascade_n", "avg_extra", "max_extra", "repairs"
    for (f in ne) printf "%-15s %6d %11.1f%% %10d %10.2f %8d %8d\n", f, ne[f], 100 * loc[f] / ne[f], casc[f] + 0, ex[f] / ne[f], mx[f], rp[f] + 0
    if (NE) printf "%-15s %6d %11.1f%% %10s %10.2f %8d %8d\n", "ALL", NE, 100 * (NE - LOCN) / NE, "", EX / NE, MX, RP
    printf "repair attempts (message offered a did-you-mean and it was applied): %d  fixed_tests %d  fixed(check only) %d  not_fixed %d\n", RP, RR["fixed_tests"], RR["fixed"], RR["not_fixed"]
    print "\nSecond compiler (alt column, accepted mutants): per family REJ / ok"
    for (f in tot) if (altrej[f] + altok[f] > 0) printf "  %-15s REJ %d  ok %d\n", f, altrej[f], altok[f]
    print "\nSILENT after allowlist (family, file:line, mutated line)"
    for (i = 1; i <= nl; i++) print lst[i]
    print "\nD? rows by message template (count, template)"
    for (m in tpl) printf "%6d  %s\n", tpl[m], substr(m, 1, 150)
    print "\nD? rows (family, file:line, mutated line, first diagnostic)"
    for (i = 1; i <= nd; i++) print dl[i]
  }'
}

if [ "$SUMMARY" = 1 ]; then if [ $# -gt 0 ]; then summary "$@"; else summary "$WORK"; fi; exit 0; fi
[ $# -ge 2 ] || { echo "usage: $0 [options] <hua-root> <seed-dir>   |   $0 --summary <work-dir>" >&2; exit 2; }
ROOT=$(cd "$1" && pwd); SEEDS=$(cd "$2" && pwd)
mkdir -p "$WORK/out" "$WORK/dirs"
T0=$(date +%s)
if [ ! -x "$WORK/probe" ]; then
  (cd "$ROOT" && sh hua.sh build "$HERE/silent_probe_fam2.hua" -o "$WORK/probe" >/dev/null) || { echo "silent_probe_fam2.sh: cannot build the generator" >&2; exit 1; }
fi
if [ ! -f "$WORK/jobs" ]; then
  for f in "$SEEDS"/*.hua; do
    b=$(basename "$f"); case " $SKIP $STRESS " in *" $b "*) continue ;; esac
    n=$(awk 'END { print NR }' "$f"); s=1
    while [ "$s" -le "$n" ]; do e=$((s + CHUNK - 1)); echo "$b $s $e"; s=$((e + 1)); done
  done > "$WORK/jobs"
  : > "$WORK/done"
  for b in $STRESS; do   # large-file / parser stress: check and test once, timed, no mutants
    d="$WORK/dirs/stress"; rm -rf "$d"; cp -r "$SEEDS" "$d"
    t1=$(date +%s%N); (cd "$d" && sh "$ROOT/hua.sh" check "$b" >"$WORK/stress.chk" 2>&1); rc=$?; t2=$(date +%s%N)
    (cd "$d" && sh "$ROOT/hua.sh" test "$b" 2>&1 | tail -1 >"$WORK/stress.tst")
    echo "STRESS $b check_rc=$rc check_ms=$(( (t2 - t1) / 1000000 )) size=$(wc -c <"$d/$b") test=$(cat "$WORK/stress.tst") check=$(head -c 120 "$WORK/stress.chk" | head -1)" >> "$WORK/stress.txt"
  done
fi
TOTAL=$(awk 'END { print NR }' "$WORK/jobs")
while :; do
  batch=""; k=0
  while read -r b s e; do
    grep -q "^$b $s $e\$" "$WORK/done" && continue
    batch="$batch
$b $s $e"; k=$((k + 1)); [ "$k" -ge "$JOBS" ] && break
  done < "$WORK/jobs"
  [ -n "$batch" ] || break
  [ $(( $(date +%s) - T0 )) -lt "$BUDGET" ] || { echo "PARTIAL: $(awk 'END { print NR }' "$WORK/done") of $TOTAL chunks done in $WORK; run the same command again to continue"; exit 3; }
  i=0
  for job in $(echo "$batch" | tr ' ' '#'); do
    set -- $(echo "$job" | tr '#' ' '); b=$1; s=$2; e=$3; i=$((i + 1))
    d="$WORK/dirs/j$i"; rm -rf "$d"; cp -r "$SEEDS" "$d"; rm -f "$WORK/out/$b.$s.tsv"
    ( "$WORK/probe" "$ROOT" "$d" "$b" "$s" "$e" "$WORK/out/$b.$s.tsv" $ROOT2 > "$WORK/out/$b.$s.log" 2>&1 ) &
  done
  wait
  for job in $(echo "$batch" | tr ' ' '#'); do
    set -- $(echo "$job" | tr '#' ' ')
    if [ -s "$WORK/out/$1.$2.log" ]; then echo "$1 $2 $3" >> "$WORK/done"; else echo "silent_probe_fam2.sh: chunk $1 $2 $3 gave no summary line" >&2; echo "$1 $2 $3" >> "$WORK/done"; fi
  done
done
echo "DONE: $TOTAL chunks in $WORK (seconds: $(( $(date +%s) - T0 )))"
summary "$WORK" | head -20
