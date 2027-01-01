#!/bin/sh
# `hua impact` and the callers/references of `hua context` look at the whole project (every .hua file under the entry file's folder), not only at the
# files the entry `use`s. Fixtures p1..p4 each hold a hand-listed answer (golden/*.expected, in the DEF/REF format of `hua impact`); the site counts of
# those lists are the ground truth. Run by tools/gate (and alone: sh compiler/tests/impact_project/run.sh). Prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; T=$(mktemp -d "${TMPDIR:-/tmp}/impact.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL impact_project: $1"; fail=1; }
I=compiler/tests/impact_project; G=$I/golden
rc_of() { "$@" >"$T/o.txt" 2>"$T/e.txt"; echo $?; }
same() { cmp -s "$1" "$2" || bad "$3 differs: $(diff "$1" "$2" | head -n 6 | tr '\n' '|')"; }
sites() { grep -Ec '^(DEF|REF) ' "$1"; }

# 1 hand-listed answers on four multi-file fixtures: callers in other files, tests in other files, Type.Variant, module.name, folder/module.name
"$H" impact $I/p1/app.hua Shape >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p1_Shape.expected" "impact p1 Shape"
[ "$(sites "$T/a.txt")" = 22 ] || bad "p1 Shape should have 22 sites, has $(sites "$T/a.txt")"
"$H" impact $I/p2/main.hua with_tax >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p2_with_tax.expected" "impact p2 with_tax"
[ "$(sites "$T/a.txt")" = 5 ] || bad "p2 with_tax should have 5 sites, has $(sites "$T/a.txt")"
"$H" impact $I/p3/main.hua Error.TooDeep >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p3_TooDeep.expected" "impact p3 Error.TooDeep"
[ "$(sites "$T/a.txt")" = 5 ] || bad "p3 Error.TooDeep should have 5 sites, has $(sites "$T/a.txt")"
"$H" impact $I/p3/lib.hua parse >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p3_parse.expected" "impact p3 parse (other.parse is not a site)"
[ "$(sites "$T/a.txt")" = 3 ] || bad "p3 parse should have 3 sites, has $(sites "$T/a.txt")"
"$H" impact $I/p4/shapes.hua area >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p4_area.expected" "impact p4 area (field, parameter, local and variant field are not sites)"
"$H" impact $I/p4/main.hua calc.area >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p4_calc_area.expected" "impact p4 calc.area"
"$H" impact $I/p4/main.hua sub/shapes.area >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p4_sub_shapes_area.expected" "impact p4 sub/shapes.area (shapes.area of the other folder is not a site)"
"$H" impact $I/p3/main.hua lib.parse >"$T/a.txt" 2>&1
[ "$(sites "$T/a.txt")" = 3 ] || bad "impact p3 lib.parse should have 3 sites, has $(sites "$T/a.txt")"
# the answer does not depend on the working folder
"$H" impact $I/p1/app.hua Shape >"$T/a.txt" 2>&1; (cd $I/p1 && "$H" impact app.hua Shape >"$T/b.txt" 2>&1); same "$T/a.txt" "$T/b.txt" "impact from another working folder"

# 2 a name two modules declare, and the entry file does not, is ambiguous (exit 3); the entry file's own declaration wins
rc=$(rc_of "$H" impact $I/p4/main.hua area); [ "$rc" = 3 ] && [ "$(sed -n 1p "$T/o.txt")" = "AMBIGUOUS area: calc.area, shapes.area, sub/shapes.area" ] || bad "impact of an ambiguous name: rc $rc, $(sed -n 1p "$T/o.txt")"
rc=$(rc_of "$H" impact $I/p4/shapes.hua area); [ "$rc" = 0 ] || bad "the entry file's own area should win, got exit $rc"
rc=$(rc_of "$H" impact $I/p4/shapes.hua nothing_here); [ "$rc" = 3 ] && grep -q 'no definitions or references found' "$T/o.txt" || bad "an unknown name should say so and exit 3 (rc $rc)"

# 3 a `>>` block belongs to the rule right below it (no blank line between); after a blank line it is top level
printf 'rule f() Int\n    1\nend\n>> f() == 1\nrule g() Int\n    2\nend\n\n>> f() == 1\n\nrule h() Int\n    3\nend\n' >"$T/t.hua"
"$H" impact "$T/t.hua" f >"$T/a.txt" 2>&1; printf 'IMPACT f: 3 sites, 1 files, 1 test rules\nDEF t.hua:1 rule f() Int\nREF t.hua:4 test in rule g\nREF t.hua:9 test\n' >"$T/b.txt"; same "$T/a.txt" "$T/b.txt" "impact f: a >> block counts for the rule below it"

# 4 comments and strings are not sites; an f-string hole is; a local, a parameter, a field and a `when` binder hide the name inside their rule
cat >"$T/s.hua" <<'EOT'
data Box
    area Int
end

rule area(n Int) Int
    n
end

// area(1) in a comment
rule shown() Text
    x = "area(1)"
    f"{area(2)} {x}"
end

rule param(area Int) Int
    area + 1
end

rule local() Int
    area = 3
    area + 1
end

rule binder(b Box) Int
    each area from [1, 2]
        return area
    end
    b.area
end

rule real() Int
    area(4)
end
EOT
"$H" impact "$T/s.hua" area >"$T/a.txt" 2>&1; printf 'IMPACT area: 3 sites, 1 files, 0 test rules\nDEF s.hua:5 rule area(n Int) Int\nREF s.hua:12 call in rule shown\nREF s.hua:32 call in rule real\n// used by 2 rules: shown, real\n' >"$T/b.txt"; same "$T/a.txt" "$T/b.txt" "comments, strings, shadowing"

# 5 the folder tree is the project: dot folders and build output (a build folder with no .hua beneath it) are skipped; links to folders are not followed (no loop/loop/ paths, no repeated sites)
mkdir "$T/tree"; cp -R $I/p1/. "$T/tree/"; mkdir "$T/tree/.hidden" "$T/tree/build"; cp $I/p1/tests/deep.hua "$T/tree/.hidden/h.hua"; mkdir "$T/tree/build/obj"; printf "int x;\n" >"$T/tree/build/b.c"; printf "x" >"$T/tree/build/obj/b.o"; mkdir "$T/tree/build/.cache"; cp $I/p1/tests/deep.hua "$T/tree/build/.cache/b.hua"
(cd "$T/tree" && ln -s . loop && ln -s . tree && ln -s .. up)
"$H" impact "$T/tree/app.hua" Shape >"$T/a.txt" 2>&1; same "$T/a.txt" "$G/p1_Shape.expected" "impact on a tree with dot folders, build and link loops"
# 5b (group 20) a build folder with .hua beneath it is source (src/build/ categories) and is read
mkdir -p "$T/tree/sub/build/perf"; cp $I/p1/tests/deep.hua "$T/tree/sub/build/perf/b.hua"
"$H" impact "$T/tree/app.hua" Shape >"$T/a.txt" 2>&1; grep -Fq "REF sub/build/perf/b.hua:" "$T/a.txt" && grep -Fq "IMPACT Shape: 24 sites, 5 files" "$T/a.txt" || bad "impact skips a build folder that holds .hua: $(head -n 3 "$T/a.txt" | tr "\n" "|")"
"$H" context "$T/tree/app.hua" total >"$T/a.txt" 2>&1; grep -Eq "(loop|tree|up)/" "$T/a.txt" && bad "context on a tree with link loops names a path through a link"
mkdir -p "$T/deep/a/b/c/d/e/f"; printf 'rule first() Int\n    1\nend\n' >"$T/deep/m.hua"
printf 'use m\n\nrule x() Int\n    m.first()\nend\n' >"$T/deep/a/b/c/d/e/ok.hua"; printf 'use m\n\nrule y() Int\n    m.first()\nend\n' >"$T/deep/a/b/c/d/e/f/toodeep.hua"
"$H" impact "$T/deep/m.hua" first >"$T/a.txt" 2>&1; grep -q 'a/b/c/d/e/ok' "$T/a.txt" || bad "five folders down should be read"; grep -q 'toodeep' "$T/a.txt" && bad "six folders down should not be read"

# 6 the project is cut at 5000 files and at 16 MB (impact.MAX_FILES, MAX_BYTES), with a notice
mkdir "$T/many"; printf 'rule first() Int\n    1\nend\n' >"$T/many/a.hua"; n=0
while [ $n -lt 5010 ]; do printf 'rule r%s() Int\n    1\nend\n' $n >"$T/many/f$n.hua"; n=$((n + 1)); done
"$H" impact "$T/many/a.hua" first >"$T/a.txt" 2>&1; [ "$(tail -n 1 "$T/a.txt")" = "(project cut at 5000 files)" ] || bad "impact on 5011 files should end with the 5000-file notice: $(tail -n 1 "$T/a.txt")"
"$H" impact $I/p3/lib.hua parse 2>&1 | grep -q 'project cut' && bad "a small project must not print a cut notice"
mkdir "$T/big"; printf 'rule first() Int\n    1\nend\n' >"$T/big/a.hua"; n=1
while [ $n -le 70 ]; do yes '// padding padding padding padding padding padding padding' | head -c 250000 >"$T/big/b$n.hua"; n=$((n + 1)); done
"$H" impact "$T/big/a.hua" first >"$T/a.txt" 2>&1; [ "$(tail -n 1 "$T/a.txt")" = "(project cut at 16 MB)" ] || bad "impact on 17.5 MB of files should end with the 16 MB notice: $(tail -n 1 "$T/a.txt")"

# 7 context: callers come from the whole project, tests included; a type lists its references
"$H" context $I/p3/lib.hua parse --no-core >"$T/a.txt" 2>&1; sed -n '/^=== callers ===$/,/^$/p' "$T/a.txt" >"$T/cb.txt"
grep -q 'rule run(t Text, d Int) Text  // main.hua:4' "$T/cb.txt" && grep -q 'rule deep_arrays() Bool  // tests/hostile.hua:3' "$T/cb.txt" || bad "context callers of p3 parse: $(tr '\n' '|' <"$T/cb.txt")"
grep -q 'other' "$T/cb.txt" && bad "context callers of p3 parse names the other module's parse"
"$H" context $I/p4/shapes.hua area --no-core >"$T/a.txt" 2>&1; sed -n '/^=== callers ===$/,/^$/p' "$T/a.txt" | grep -c '  // ' | { read k; [ "$k" -eq 2 ] || bad "context callers of p4 area should be real_use and run, got $k"; }
"$H" context $I/p1/shapes.hua Shape --type --no-core >"$T/a.txt" 2>&1; sed -n '/^=== references ===$/,$p' "$T/a.txt" | sed 1d | sed -E 's/^(DEF|REF) entry:/\1 shapes:/' >"$T/refs.txt"
[ "$(grep -Ec '^(DEF|REF) ' "$T/refs.txt")" = 22 ] || bad "context --type Shape should list 22 references, lists $(grep -Ec '^(DEF|REF) ' "$T/refs.txt")"


# 8 a name is hidden only where it is in scope: a parameter, `each` variable, local or `when` binder does not hide real uses above its declaration, and the
# `>>` lines attached above a rule are outside the rule's own names
mkdir "$T/h"; cat >"$T/h/h1.hua" <<'EOT'
rule area(n Int) Int
    n
end

rule early() Int
    x = area(1)
    each area from [1, 2]
        x += area
    end
    x
end

rule early_when(h Int?) Int
    y = area(2)
    when h
        Hold(area) => return area + y
        Absent => return y
    end
    0
end

>> g(area(2)) == 5
rule g(area Int) Int
    area + 3
end
EOT
"$H" impact "$T/h/h1.hua" area >"$T/a.txt" 2>&1; printf 'IMPACT area: 4 sites, 1 files, 1 test rules\nDEF h1.hua:1 rule area(n Int) Int\nREF h1.hua:6 call in rule early\nREF h1.hua:14 call in rule early_when\nREF h1.hua:22 test in rule g\n// used by 2 rules: early, early_when\n' >"$T/b.txt"; same "$T/a.txt" "$T/b.txt" "scope: uses above a declaration are sites"

# 9 `context` finds the callers in other files whatever mix of absolute, relative and ./ paths names the focus file and --entry
mkdir -p "$T/m/a"; printf 'rule area(n Int) Int\n    n\nend\n' >"$T/m/a/shapes.hua"; printf 'use shapes\n\nrule main(sys)\n    sys.print(Text(shapes.area(1)))\nend\n' >"$T/m/a/app.hua"
callers() { sed -n '/^=== callers ===$/,/^$/p'; }
(cd "$T/m" && "$H" context a/shapes.hua area --no-core --entry a/app.hua 2>&1 | callers >"$T/c1.txt"
 "$H" context "$T/m/a/shapes.hua" area --no-core --entry "$T/m/a/app.hua" 2>&1 | callers >"$T/c2.txt"
 "$H" context a/shapes.hua area --no-core --entry "$T/m/a/app.hua" 2>&1 | callers >"$T/c3.txt"
 "$H" context "$T/m/a/shapes.hua" area --no-core --entry a/app.hua 2>&1 | callers >"$T/c4.txt"
 "$H" context ./a/shapes.hua area --no-core --entry ./a/app.hua 2>&1 | callers >"$T/c5.txt"
 "$H" context ./a/shapes.hua area --no-core --entry "$T/m/./a/../a/app.hua" 2>&1 | callers >"$T/c6.txt")
grep -q 'rule main' "$T/c1.txt" || bad "context with relative paths lost the caller: $(tr '\n' '|' <"$T/c1.txt")"
for k in 2 3 4 5 6; do same "$T/c1.txt" "$T/c$k.txt" "context callers, path form $k"; done
rc=$(rc_of "$H" impact "$T/m/a/shapes.txt" area); [ "$rc" = 1 ] || bad "a non-.hua entry should exit 1, got $rc"
printf 'SECRET-CONTENT\n' >"$T/m/a/notes.txt"; "$H" impact "$T/m/a/notes.txt" area >"$T/a.txt" 2>&1; grep -q SECRET "$T/a.txt" && bad "a non-.hua entry must not echo its content"
"$H" impact x.hua 2>&1 | grep -q "exit codes" || bad "the impact usage should state the exit codes"

# 10 costs and silent cuts: one file over 1 MB, 500 folders, folders deeper than 5, a link to a file outside the project, files that do not parse
mkdir -p "$T/c/proj"; printf 'rule first() Int\n    1\nend\n' >"$T/c/proj/a.hua"
yes '// padding padding padding padding' | head -c 1100000 >"$T/c/proj/huge.hua"
printf 'rule broken(\n' >"$T/c/proj/broken.hua"; printf 'rule outside() Int\n    2\nend\n' >"$T/c/out.hua"; ln -s ../out.hua "$T/c/proj/link.hua"
"$H" impact "$T/c/proj/a.hua" first >"$T/a.txt" 2>&1
grep -q '^(1 files skipped: over 1024 KB: huge.hua)$' "$T/a.txt" || bad "a 1.1 MB file should be skipped with a notice naming it: $(tail -n 4 "$T/a.txt" | tr '\n' '|')"
grep -q 'broken.hua' "$T/a.txt" || bad "the notice for files that do not parse should name them"
grep -q 'link.hua' "$T/a.txt" || bad "a link to a file outside the project should be named in a notice"
"$H" impact "$T/deep/m.hua" first 2>&1 | grep -q '^(1 folders deeper than 5 not read)$' || bad "folders deeper than 5 should be counted in a notice"
mkdir "$T/f"; printf 'rule first() Int\n    1\nend\n' >"$T/f/a.hua"; n=0; while [ $n -lt 1000 ]; do mkdir "$T/f/d$n"; n=$((n + 1)); done
t0=$(date +%s); "$H" impact "$T/f/a.hua" first >"$T/a.txt" 2>&1; t1=$(date +%s)
[ "$(tail -n 1 "$T/a.txt")" = "(project cut at 500 folders)" ] || bad "1000 folders should end with the 500-folder notice: $(tail -n 1 "$T/a.txt")"
# a guard against a blow-up, not a speed budget: it takes 0.2 s on a Mac mini, and a shared CI runner has taken 2
[ $((t1 - t0)) -lt 10 ] || bad "1000 empty folders took $((t1 - t0)) s, should be under 10"
n=0; while [ $n -lt 8 ]; do printf 'rule broken(\n' >"$T/c/proj/bad$n.hua"; n=$((n + 1)); done
"$H" impact "$T/c/proj/a.hua" first 2>&1 | grep -q '+4 more' || bad "the list of files that do not parse should end with +N more"

# 11 an f-string inside an f-string hole is read too
mkdir "$T/nn"; printf 'rule area(n Int) Int\n    n\nend\n\nrule nest() Text\n    f"{f"{area(3)}"}"\nend\n' >"$T/nn/n.hua"
"$H" impact "$T/nn/n.hua" area >"$T/a.txt" 2>&1; printf 'IMPACT area: 2 sites, 1 files, 0 test rules\nDEF n.hua:1 rule area(n Int) Int\nREF n.hua:6 call in rule nest\n// used by 1 rule: nest\n' >"$T/b.txt"; same "$T/a.txt" "$T/b.txt" "nested f-string"

# 12 (B1) a skipped or cut file makes the answer INCOMPLETE: first line, exit 3, also when the answer would be "not found" and for `context`
mkdir "$T/inc"; printf 'rule first() Int\n    1\nend\n' >"$T/inc/app.hua"
{ printf 'rule check_bundle() Int\n    2\nend\n'; yes '// padding padding padding padding' | head -c 1100000; } >"$T/inc/checker.hua"
rc=$(rc_of "$H" impact "$T/inc/app.hua" check_bundle)
[ "$rc" = 3 ] && [ "$(sed -n 1p "$T/o.txt")" = "INCOMPLETE: 1 file(s) skipped (checker.hua)" ] || bad "impact of a name in a skipped file: rc $rc, first line: $(sed -n 1p "$T/o.txt")"
rc=$(rc_of "$H" impact "$T/inc/app.hua" first)
[ "$rc" = 3 ] && [ "$(sed -n 1p "$T/o.txt")" = "INCOMPLETE: 1 file(s) skipped (checker.hua)" ] && grep -q '^DEF app.hua:1 rule first' "$T/o.txt" || bad "impact with a found name and a skipped file: rc $rc, first line: $(sed -n 1p "$T/o.txt")"
rc=$(rc_of "$H" context "$T/inc/app.hua" first --no-core)
[ "$rc" = 3 ] && [ "$(sed -n 1p "$T/o.txt")" = "INCOMPLETE: 1 file(s) skipped (checker.hua)" ] && grep -q '^=== rule first' "$T/o.txt" || bad "context with a skipped file: rc $rc, first line: $(sed -n 1p "$T/o.txt")"
printf 'rule broken(\n' >"$T/inc/b1.hua"; printf 'rule broken(\n' >"$T/inc/b2.hua"; rm "$T/inc/checker.hua"
rc=$(rc_of "$H" impact "$T/inc/app.hua" first)
[ "$rc" = 3 ] && [ "$(sed -n 1p "$T/o.txt")" = "INCOMPLETE: 2 file(s) skipped (b1.hua, b2.hua)" ] || bad "impact with two files that do not parse: rc $rc, first line: $(sed -n 1p "$T/o.txt")"
rc=$(rc_of "$H" impact "$T/many/a.hua" first); [ "$rc" = 3 ] && [ "$(sed -n 1p "$T/o.txt" | cut -c1-12)" = "INCOMPLETE: " ] || bad "impact on a project cut at 5000 files: rc $rc, first line: $(sed -n 1p "$T/o.txt")"
rc=$(rc_of "$H" impact $I/p3/lib.hua parse); [ "$rc" = 0 ] && ! grep -q INCOMPLETE "$T/o.txt" || bad "a complete project must not say INCOMPLETE (rc $rc)"

# 13 (B3) one exit code table: 0 ok, 1 failed or refused, 2 usage, 3 ambiguous, unknown symbol or incomplete
rc=$(rc_of "$H" impact); [ "$rc" = 2 ] || bad "impact with no arguments should exit 2, got $rc"
rc=$(rc_of "$H" impact x.hua); [ "$rc" = 2 ] || bad "impact with one argument should exit 2, got $rc"
rc=$(rc_of "$H" impact "$T/no_such_file.hua" area); [ "$rc" = 1 ] || bad "impact on a file that is not there should exit 1, got $rc"
rc=$(rc_of "$H" context); [ "$rc" = 2 ] || bad "context with no arguments should exit 2, got $rc"
rc=$(rc_of "$H" context $I/p3/lib.hua); [ "$rc" = 2 ] || bad "context without a rule name should exit 2, got $rc"
rc=$(rc_of "$H" context $I/p3/lib.hua parse --nope); [ "$rc" = 2 ] || bad "context with an unknown flag should exit 2, got $rc"
rc=$(rc_of "$H" context "$T/no_such_file.hua" area); [ "$rc" = 1 ] || bad "context on a file that is not there should exit 1, got $rc"
rc=$(rc_of "$H" context $I/p3/lib.hua no_such_rule --no-core); [ "$rc" = 1 ] || bad "context of a rule that is not there should exit 1, got $rc"
rc=$(rc_of "$H" outline); [ "$rc" = 2 ] || bad "outline with no arguments should exit 2, got $rc"
rc=$(rc_of "$H" outline --nope $I/p3/lib.hua); [ "$rc" = 2 ] || bad "outline with an unknown flag should exit 2, got $rc"
rc=$(rc_of "$H" outline "$T/no_such_file.hua"); [ "$rc" = 1 ] || bad "outline of a file that is not there should exit 1, got $rc"
rc=$(rc_of "$H" outline $I/p3/lib.hua); [ "$rc" = 0 ] || bad "outline should exit 0, got $rc"
rc=$(rc_of "$H" fm); [ "$rc" = 2 ] || bad "fm with no arguments should exit 2, got $rc"
rc=$(rc_of "$H" fm --nope); [ "$rc" = 2 ] || bad "fm with an unknown flag should exit 2, got $rc"
rc=$(rc_of "$H" fm "$T/no_such_file.hua"); [ "$rc" = 1 ] || bad "fm of a file that is not there should exit 1, got $rc"

# 14 (B9) context shows the tests written below the rule (and above), at most 12 lines
cat >"$T/ct.hua" <<'EOT'
>> area(0) == 0
rule area(n Int) Int
    n * 2
end

rule other() Int
    area(1)
end

>> area(2) == 4
>> other() == 2
>> area(3) == 6
EOT
"$H" context "$T/ct.hua" area --no-core >"$T/a.txt" 2>&1
sed -n '/^=== tests ===$/,/^$/p' "$T/a.txt" >"$T/tt.txt"
grep -q '>> area(0) == 0' "$T/tt.txt" && grep -q '>> area(2) == 4  // line 10' "$T/tt.txt" && grep -q '>> area(3) == 6  // line 12' "$T/tt.txt" || bad "context tests section lacks a test of the rule: $(tr '\n' '|' <"$T/tt.txt")"
grep -q 'other()' "$T/tt.txt" && bad "context tests section lists a test of another rule"
{ printf 'rule area(n Int) Int\n    n\nend\n\n'; n=1; while [ $n -le 15 ]; do printf '>> area(%s) == %s\n' $n $n; n=$((n + 1)); done; } >"$T/ct2.hua"
"$H" context "$T/ct2.hua" area --no-core >"$T/a.txt" 2>&1; sed -n '/^=== tests ===$/,/^$/p' "$T/a.txt" >"$T/tt.txt"
[ "$(grep -c '^>> ' "$T/tt.txt")" = 12 ] && grep -q '^(+3 more)$' "$T/tt.txt" || bad "context tests section should hold 12 lines and (+3 more): $(tr '\n' '|' <"$T/tt.txt")"
"$H" context $I/p3/lib.hua parse --no-core 2>&1 | grep -q '^=== tests ===$' && bad "a rule with no tests should print no tests section"

# 15 (B10) context --project: the whole project in one answer; raw source when under 4 KB, else the outline
mkdir "$T/sp"; printf 'use helper\n\n// MARKER-ENTRY\nrule main(sys)\n    sys.print(Text(helper.twice(2)))\nend\n' >"$T/sp/app.hua"
printf '// MARKER-HELPER\nrule twice(n Int) Int\n    n * 2\nend\n' >"$T/sp/helper.hua"
rc=$(rc_of "$H" context --project "$T/sp/app.hua")
[ "$rc" = 0 ] && grep -q 'MARKER-ENTRY' "$T/o.txt" && grep -q 'MARKER-HELPER' "$T/o.txt" && grep -q '^=== helper.hua ===$' "$T/o.txt" && ! grep -q '// line ' "$T/o.txt" || bad "context --project on a small project should print the raw source: rc $rc, $(head -n 3 "$T/o.txt" | tr '\n' '|')"
n=0; while [ $n -lt 120 ]; do printf '// MARKER-PAD padding padding padding padding\nrule pad%s() Int\n    %s\nend\n' $n $n; n=$((n + 1)); done >>"$T/sp/helper.hua"
rc=$(rc_of "$H" context --project "$T/sp/app.hua")
[ "$rc" = 0 ] && ! grep -q 'MARKER-' "$T/o.txt" && grep -q '^rule twice(n Int) Int  // line 2$' "$T/o.txt" && grep -q '^=== helper ===$' "$T/o.txt" || bad "context --project on a big project should print the outline: rc $rc, $(head -n 4 "$T/o.txt" | tr '\n' '|')"
rc=$(rc_of "$H" context --project); [ "$rc" = 2 ] || bad "context --project without a file should exit 2, got $rc"

# 16 (B11) a record field is not tracked: say so, exit 3
rc=$(rc_of "$H" impact $I/p4/shapes.hua area)
mkdir "$T/fld"; printf 'data Item\n    name Text\n    qty Int\nend\n\nrule total(it Item) Int\n    it.qty\nend\n' >"$T/fld/cli.hua"
rc=$(rc_of "$H" impact "$T/fld/cli.hua" qty)
[ "$rc" = 3 ] && [ "$(sed -n 1p "$T/o.txt")" = 'NOT TRACKED: qty is a field of Item; field uses are not tracked' ] || bad "impact of a record field: rc $rc, $(sed -n 1p "$T/o.txt")"
rc=$(rc_of "$H" impact "$T/fld/cli.hua" Item); [ "$rc" = 0 ] || bad "impact of a type should still exit 0, got $rc"
rc=$(rc_of "$H" impact "$T/fld/cli.hua" nothing_here); [ "$rc" = 3 ] && grep -q 'no definitions or references found' "$T/o.txt" && ! grep -q 'NOT TRACKED' "$T/o.txt" || bad "impact of an unknown name keeps its own message: rc $rc"

# 17 300 KB files are read (limit is 1 MB so compiler/src/checker.hua is searchable), and symlinks to sibling folders are skipped via Info.is_link
mkdir -p "$T/sib/real_sub"
printf 'use real_sub.lib\n\nrule main(sys)\n    sys.print(Text(lib.ping()))\nend\n' >"$T/sib/app.hua"
{ printf 'rule ping() Int\n    42\nend\n'; yes '// padding padding padding padding' | head -c 300000; } >"$T/sib/real_sub/lib.hua"
ln -s real_sub "$T/sib/link_sub"
rc=$(rc_of "$H" impact "$T/sib/app.hua" ping)
[ "$rc" = 0 ] && ! grep -q 'INCOMPLETE' "$T/o.txt" && grep -q 'DEF real_sub/lib.hua:1' "$T/o.txt" && ! grep -q 'link_sub' "$T/o.txt" || bad "300 KB file + sibling symlink skip: rc $rc, $(tr '\n' '|' <"$T/o.txt")"

[ $fail -eq 0 ] && echo "impact_project: ok"
exit $fail
