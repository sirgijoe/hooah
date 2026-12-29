#!/bin/sh
# Group 19 (module roots, docs/DESIGN-module-roots.md): checks that are not one fixture. Each step of the build plan has its checks here; the fixtures
# themselves are in MANIFEST.txt. Runs on Linux and macOS (run.ps1 is the Windows twin for the path-case items).
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; H="$ROOT/bin/hua"; D=compiler/tests/modroot; T=$(mktemp -d "${TMPDIR:-/tmp}/modroot.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL modroot: $1"; fail=1; }
one() { tr '\n' '|' <"$1" | head -c 400; }
# S2 the answer does not depend on the folder the command runs in
sh "$HS" test "$D/proj/fishing/plan.hua" >"$T/a" 2>&1
(cd "$D/proj" && sh "$HS" test fishing/plan.hua) >"$T/b" 2>&1
(cd "$D/proj/fishing" && sh "$HS" test plan.hua) >"$T/c" 2>&1
grep -Fq '3 examples: 3 passed, 0 failed' "$T/a" && cmp -s "$T/a" "$T/b" && cmp -s "$T/a" "$T/c" || bad "S2 working folder: $(one "$T/a") / $(one "$T/b") / $(one "$T/c")"
# S2 a failing example in a module below the root names its file under the root
cp -r "$D/proj" "$T/p1"; printf '\n>> kind() == "fly"\n' >>"$T/p1/fishing/bait.hua"
HUA_TEST_HINT=0 sh "$HS" test "$T/p1/app.hua" >"$T/o" 2>&1; rc=$?
[ $rc -ne 0 ] && grep -Fq 'FAIL fishing/bait.hua: line' "$T/o" || bad "S2 FAIL label (rc $rc): $(one "$T/o")"
# S3 one name per module: the generated C names the alias
"$H" test "$D/alias/app.hua" "$T/alias.c" >/dev/null 2>&1 && grep -Eq "m[0-9]+_fishing_setup_rule_name" "$T/alias.c" && grep -Eq "m[0-9]+_automotive_setup_rule_name" "$T/alias.c" && ! grep -Eq "m[0-9]+_setup_rule_" "$T/alias.c" || bad "S3 C names: $(grep -Eo "m[0-9]+_[a-z_]*rule_name" "$T/alias.c" | sort -u | tr "\n" " ")"
# S5 the shadow rule: an empty hua.toml in inner/src makes it its own project, and library.hua gets its own pf.hua
cp -r "$D/shadow" "$T/sh1"; : >"$T/sh1/inner/src/hua.toml"
sh "$HS" test "$T/sh1/inner/src/library.hua" >"$T/o" 2>&1 && grep -Fq '1 examples: 1 passed, 0 failed' "$T/o" || bad "S5 marker fixes the shadow: $(one "$T/o")"
# S5 a plugins folder or a trust file below the root is an error, not ignored
cp -r "$D/proj" "$T/p2"; mkdir -p "$T/p2/fishing/plugins/demo"; cp "$D/plug/plugins/demo/"* "$T/p2/fishing/plugins/demo/"
sh "$HS" check "$T/p2/fishing/plan.hua" >"$T/o" 2>&1; rc=$?
[ $rc -ne 0 ] && grep -Fq 'plugins live in' "$T/o" || bad "S5 stray plugin (rc $rc): $(one "$T/o")"
cp -r "$D/proj" "$T/p3"; mkdir -p "$T/p3/fishing/plugins"; printf '{"format": 1, "plugins": {}}\n' >"$T/p3/fishing/plugins/TRUSTED.json"
sh "$HS" check "$T/p3/fishing/plan.hua" >"$T/o" 2>&1; rc=$?
[ $rc -ne 0 ] && grep -Fq 'TRUSTED.json is not read' "$T/o" || bad "S5 stray TRUSTED.json (rc $rc): $(one "$T/o")"
# S6 two files whose names differ only by case (Linux only: Windows and macOS cannot hold both)
cp -r "$D/proj" "$T/p4"; cp "$T/p4/fishing/bait.hua" "$T/p4/fishing/Bait.hua"
if [ -f "$T/p4/fishing/Bait.hua" ] && [ -f "$T/p4/fishing/bait.hua" ] && ! cmp -s "$T/p4/fishing/Bait.hua" /dev/null && [ "$(ls "$T/p4/fishing" | grep -ci '^bait.hua$')" = 2 ]; then
  sh "$HS" check "$T/p4/fishing/plan.hua" >"$T/o" 2>&1; rc=$?
  [ $rc -ne 0 ] && grep -Fq 'differ only by case' "$T/o" || bad "S6 case twins (rc $rc): $(one "$T/o")"
fi
# S8 the tools follow the module root and the `use` paths
sh "$HS" impact "$D/proj/app.hua" double >"$T/o" 2>&1
grep -Fq 'DEF pf.hua:2' "$T/o" && grep -Fq 'REF fishing/plan.hua:' "$T/o" && grep -Fq 'REF automotive/oil.hua:' "$T/o" || bad "S8 impact: $(one "$T/o")"
sh "$HS" deps "$D/proj/fishing/plan.hua" >"$T/o" 2>&1
grep -Fq 'pf (6 lines): double' "$T/o" && grep -Fq 'bait (fishing/bait.hua, 5 lines): kind' "$T/o" || bad "S8 deps: $(one "$T/o")"
sh "$HS" context "$D/proj/fishing/plan.hua" trip --no-core >"$T/o" 2>&1
grep -Fxq 'use fishing.bait' "$T/o" && grep -Fq 'rule kind() Text  // fishing/bait.hua:1' "$T/o" || bad "S8 context: $(one "$T/o")"
cp -r "$D/proj" "$T/p5"; sh "$HS" rename "$T/p5/pf.hua" double twice >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'pf.twice(n)' "$T/p5/fishing/plan.hua" && grep -Fq 'pf.twice(n)' "$T/p5/automotive/oil.hua" || bad "S8 rename pf rule (rc $rc): $(one "$T/o")"
cp -r "$D/alias" "$T/a1"; sh "$HS" rename "$T/a1/fishing/setup.hua" name label >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'fishing_setup.label()' "$T/a1/app.hua" && grep -Fq 'automotive_setup.name()' "$T/a1/app.hua" || bad "S8 rename through an alias (rc $rc): $(one "$T/o")"
cp -r "$D/proj" "$T/p6"; printf 'rule kind() Text\n    "worm"\nend\n' | sh "$HS" patch "$T/p6/fishing/bait.hua" kind --stdin >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Eq '^users: ' "$T/o" || bad "S8 patch users (rc $rc): $(one "$T/o")"
cp -r "$D/proj" "$T/p7"; sh "$HS" new gear "$T/p7/fishing" >"$T/o" 2>&1 && head -n 1 "$T/p7/fishing/gear_test.hua" | grep -Fxq 'use fishing.gear' && sh "$HS" test "$T/p7/fishing/gear_test.hua" >/dev/null 2>&1 || bad "S8 new in a subfolder: $(one "$T/o") $(head -n 1 "$T/p7/fishing/gear_test.hua" 2>/dev/null)"
sh "$HS" status "$D/proj" >"$T/o" 2>&1; grep -q '^module root: .*proj (.*proj/hua.toml)$' "$T/o" || bad "S8 status root line: $(one "$T/o")"
sh "$HS" status "$D/flat" >"$T/o" 2>&1; grep -q '^module root:' "$T/o" && bad "S8 status prints a root line without hua.toml: $(one "$T/o")"
# S9 hua test <folder> [--recursive]
# B74: the reject fixtures bad_*.hua have no examples and do not compile, so the folder as it is fails; the other checks use a copy without them
sh "$HS" test "$D/proj" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq '7 files, 5 FAIL (bad_case.hua, bad_device.hua, bad_missing.hua, bad_moved.hua, bad_plugins.hua) (5 without examples)' "$T/o" || bad "S9 files without examples are checked (rc $rc): $(one "$T/o")"
cp -r "$D/proj" "$T/p9"; rm "$T/p9"/bad_*.hua "$T/p9"/fishing/bad_*.hua
sh "$HS" test "$T/p9" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'note: 2 subfolders with examples were not tested; add --recursive' "$T/o" && grep -Fq "test $T/p9: 2 files pass" "$T/o" || bad "S9 no flag (rc $rc): $(one "$T/o")"
sh "$HS" test "$T/p9" --recursive >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq "test $T/p9: 5 files pass" "$T/o" && ! grep -q '^note' "$T/o" || bad "S9 --recursive (rc $rc): $(one "$T/o")"
cp -r "$T/p9" "$T/q1"; printf '\n>> kind() == "fly"\n' >>"$T/q1/fishing/bait.hua"
HUA_TEST_HINT=0 sh "$HS" test "$T/q1" -r >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(grep -c 'FAIL fishing/bait.hua: line 7' "$T/o")" = 1 ] && grep -Fq "5 files, 1 FAIL (fishing/bait.hua)" "$T/o" || bad "S9 inside, once (rc $rc): $(one "$T/o")"
cp -r "$T/p9" "$T/q2"; printf '\n>> double(1) == 3\n' >>"$T/q2/pf.hua"
HUA_TEST_HINT=0 sh "$HS" test "$T/q2/fishing" -r >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'FAIL pf.hua: line' "$T/o" || bad "S9 outside, still run (rc $rc): $(one "$T/o")"
HUA_TEST_HINT=0 sh "$HS" test "$T/q1" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'FAIL fishing/bait.hua: line 7' "$T/o" || bad "S9 not listed, still run (rc $rc): $(one "$T/o")"
HUA_TEST_HINT=0 sh "$HS" test "$T/q2/app.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq '5 examples: 4 passed, 1 failed' "$T/o" || bad "S9 single file unchanged (rc $rc): $(one "$T/o")"
"$H" testlist "$D/proj" --recursive >"$T/o" 2>/dev/null && cmp -s "$T/o" "$D/proj.testlist" || bad "S9 testlist order: $(one "$T/o")"
mkdir "$T/empty"; "$H" testlist "$T/empty" >/dev/null 2>&1; [ $? -eq 1 ] || bad "S9 empty folder should exit 1"
# S11 (group 20) a source folder named build is walked; a build folder with no .hua beneath it (generated output) is still skipped
B="$D/buildcat"
"$H" testlist "$B" --recursive >"$T/o" 2>/dev/null && cmp -s "$T/o" "$D/buildcat.testlist" || bad "S11 testlist build category: $(one "$T/o")"
cp -r "$B" "$T/b0"; rm "$T/b0/bad_moved.hua"
sh "$HS" test "$T/b0" --recursive >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq "test $T/b0: 3 files pass" "$T/o" || bad "S11 test -r runs build/ files (rc $rc): $(one "$T/o")"
cp -r "$T/b0" "$T/b1"; printf '\n>> speed() == 4\n' >>"$T/b1/build/perf/probe.hua"
HUA_TEST_HINT=0 sh "$HS" test "$T/b1" -r >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'FAIL build/perf/probe.hua: line' "$T/o" || bad "S11 unimported nested build module, failing example (rc $rc): $(one "$T/o")"
sh "$HS" impact "$B/app.hua" speed >"$T/o" 2>&1
grep -Fq 'DEF build/perf/probe.hua:2' "$T/o" || bad "S11 impact sees build/: $(one "$T/o")"
sh "$HS" deps "$B/app.hua" >"$T/o" 2>&1
grep -Fq 'tools (build/tools.hua, 5 lines): label' "$T/o" || bad "S11 deps: $(one "$T/o")"
cp -r "$B" "$T/b2"; mkdir -p "$T/b2/out/build/c"; printf 'x\n' >"$T/b2/out/build/c/app.c"; mkdir -p "$T/b2/out/build/.cache"; cp "$T/b2/build/tools.hua" "$T/b2/out/build/.cache/t.hua"
"$H" testlist "$T/b2" --recursive >"$T/o" 2>/dev/null && cmp -s "$T/o" "$D/buildcat.testlist" || bad "S11 generated build folders stay skipped: $(one "$T/o")"
# S12 rename in a folder reached through a link: the module root of the files below it is found by its real path
mkdir -p "$T/lk/real/sub"; : >"$T/lk/real/hua.toml"; ln -s real "$T/lk/link"
printf 'data Box\n    size Int\nend\n\nrule double(n Int) Int\n    n * 2\nend\n' >"$T/lk/real/pf.hua"
printf 'use pf\n\nrule main(sys)\n    b = pf.Box(size: 2)\n    sys.print(pf.double(b.size))\nend\n' >"$T/lk/real/sub/app.hua"
sh "$HS" rename "$T/lk/link/pf.hua" double twice >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'pf.twice(b.size)' "$T/lk/real/sub/app.hua" && grep -Fq 'rule twice(' "$T/lk/real/pf.hua" || bad "S12 rename through a linked folder (rc $rc): $(one "$T/o")"
sh "$HS" rename "$T/lk/link/pf.hua" Box.size width >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'pf.Box(width: 2)' "$T/lk/real/sub/app.hua" && grep -Fq '(b.width)' "$T/lk/real/sub/app.hua" || bad "S12 rename a field through a linked folder (rc $rc): $(one "$T/o")"
[ "$(sh "$HS" run "$T/lk/link/sub/app.hua" 2>&1)" = 4 ] && [ -L "$T/lk/link" ] || bad "S12 the renamed program: $(sh "$HS" run "$T/lk/link/sub/app.hua" 2>&1 | head -c 300)"
# S10 gate guard: no hua.toml in the repo root, compiler/ or compiler/src (it would change the compiler's own module root)
for g in . compiler compiler/src; do [ -f "$g/hua.toml" ] && bad "S10 stray marker $g/hua.toml"; done
[ $fail -eq 0 ] && echo "modroot: all checks pass"
exit $fail
