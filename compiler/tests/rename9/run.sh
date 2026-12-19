#!/bin/sh
# Group 9 (Dec 2026): `hua rename` for a record field (`Type.field`), a data/choice type and a choice variant, project-wide, code only (comments and
# string text stay), checker-typed so a same-named field of another record never changes, clash refusal, and a compile check before anything is written
# (also for rule renames). The project is proj/ (also listed in compiler/tests/MANIFEST.txt); each step works on a fresh copy.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; H="$ROOT/bin/hua"; D=compiler/tests/rename9; T=$(mktemp -d "${TMPDIR:-/tmp}/rename9.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL rename9: $1"; fail=1; }
fresh() { rm -rf "$T/p"; mkdir -p "$T/p"; cp "$D/proj/"*.hua "$T/p/"; }
same() { for f in "$D/proj/"*.hua; do cmp -s "$f" "$T/p/$(basename "$f")" || return 1; done; return 0; }
# R1 field rename across files: only Item.cost changes (not Part.cost on the same line), the declaration, `.cost` reads, `.sorted(.cost)`, a named
# argument and an f-string hole; comments, string text and f-string text stay; the project still passes; the swapped command undoes it
fresh
"$H" rename "$T/p/models.hua" Item.cost price >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/o.txt")" = "renamed Item.cost -> price: 10 lines in 3 files (models.hua, pricing.hua, report.hua)" ] || bad "R1 field rename (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
grep -qx '    price Int' "$T/p/models.hua" && [ "$(grep -cx '    cost Int' "$T/p/models.hua")" = 1 ] && grep -qx '    a.price < b.price' "$T/p/models.hua" || bad "R1 models.hua: $(tr '\n' '|' <"$T/p/models.hua")"
grep -qx '    it.price + p.cost' "$T/p/pricing.hua" && grep -qx '    p.cost' "$T/p/pricing.hua" && grep -qx '    xs.sorted(.price)' "$T/p/pricing.hua" && grep -qx '    models.Item(name: n, price: 4, qty: 1)' "$T/p/pricing.hua" && grep -qx '    f"{it.name} cost {it.price}"' "$T/p/pricing.hua" && grep -qx '// the cost of an Item plus the cost of a Part' "$T/p/pricing.hua" || bad "R1 pricing.hua: $(tr '\n' '|' <"$T/p/pricing.hua")"
grep -qx '    msg = "cost"' "$T/p/report.hua" && grep -qx '        t += x.price \* x.qty' "$T/p/report.hua" || bad "R1 report.hua: $(tr '\n' '|' <"$T/p/report.hua")"
"$HS" test "$T/p/app.hua" >"$T/t.txt" 2>&1 || bad "R1 renamed project fails: $(tr '\n' '|' <"$T/t.txt")"
"$H" rename "$T/p/models.hua" Item.price cost >/dev/null 2>&1 && same || bad "R1 the swapped field rename did not undo it"
# R2 the same field name on another record: Part.cost changes only Part
fresh
"$H" rename "$T/p/models.hua" Part.cost weight >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/o.txt")" = "renamed Part.cost -> weight: 3 lines in 2 files (models.hua, pricing.hua)" ] || bad "R2 (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
grep -qx '    it.cost + p.weight' "$T/p/pricing.hua" && grep -qx '    it.cost \* it.qty' "$T/p/models.hua" || bad "R2 files: $(tr '\n' '|' <"$T/p/pricing.hua")"
"$HS" test "$T/p/app.hua" >/dev/null 2>&1 || bad "R2 renamed project fails"
# R3 type rename across files (comments stay), then a variant rename; both undo with the swapped command
fresh
"$H" rename "$T/p/models.hua" Item Product >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -q '^renamed Item -> Product: ' "$T/o.txt" || bad "R3 type rename (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
grep -qx 'data Product' "$T/p/models.hua" && grep -qx '// models: Item and Part both have a cost field; Item is the one renamed' "$T/p/models.hua" && grep -qx 'rule by_cost(xs \[models.Product\]) \[models.Product\]' "$T/p/pricing.hua" && grep -qx '// the cost of an Item plus the cost of a Part' "$T/p/pricing.hua" && ! grep -q 'models\.Item' "$T/p/app.hua" "$T/p/report.hua" || bad "R3 files: $(tr '\n' '|' <"$T/p/pricing.hua")"
"$HS" test "$T/p/app.hua" >"$T/t.txt" 2>&1 || bad "R3 renamed project fails: $(tr '\n' '|' <"$T/t.txt")"
"$H" rename "$T/p/models.hua" Product Item >/dev/null 2>&1 && same || bad "R3 the swapped type rename did not undo it"
"$H" rename "$T/p/models.hua" Tool Gadget >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -qx '        models.Gadget => true' "$T/p/pricing.hua" && grep -qx '        return Gadget' "$T/p/models.hua" || bad "R3 variant rename (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
"$HS" test "$T/p/app.hua" >/dev/null 2>&1 || bad "R3 variant-renamed project fails"
"$H" rename "$T/p/models.hua" Gadget Tool >/dev/null 2>&1 && same || bad "R3 the swapped variant rename did not undo it"
# R4 clashes refuse and write nothing
fresh
"$H" rename "$T/p/models.hua" Item.cost qty >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q 'refused, `Item` already has a field `qty`' "$T/o.txt" && same || bad "R4 field clash (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
"$H" rename "$T/p/models.hua" Item Part >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q 'refused, `Part` is already used in models.hua' "$T/o.txt" && same || bad "R4 type clash (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
"$H" rename "$T/p/models.hua" Item.cots price >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 3 ] && grep -qx 'did you mean `cost`?' "$T/o.txt" || bad "R4 unknown field (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
# R5 compile check: a rename that passes the name checks but breaks the project (a variant name report.hua also declares) is refused, nothing written
"$H" rename "$T/p/models.hua" Tool Low >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q 'would not compile' "$T/o.txt" && grep -q 'nothing was written' "$T/o.txt" && same || bad "R5 compile check (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
"$H" rename "$T/p/pricing.hua" make Hold >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q "would not compile" "$T/o.txt" && same || bad "R5 rule rename to a built-in name (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
# R6 a `.cost` the checker cannot type refuses with the site listed instead of guessing
fresh
printf 'use models\n\nrule bad(it models.Item) Int\n    nothere(it).cost\nend\n' >"$T/p/broken.hua"
"$H" rename "$T/p/models.hua" Item.cost price >"$T/o.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q 'cannot tell the type' "$T/o.txt" && grep -q 'broken.hua:4' "$T/o.txt" && same || bad "R6 untyped site (rc $rc): $(tr '\n' '|' <"$T/o.txt")"
[ $fail -eq 0 ] && echo "rename9: all checks passed"
exit $fail
