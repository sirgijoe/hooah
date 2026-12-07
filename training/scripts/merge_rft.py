"""Merge r4 training rows with rejection-sampled rows (rules approved by Fable, 2026-11-29).
Keep every r4 row; add rft rows only from tasks where not every sample passed; drop the `source` key;
drop an rft row whose code equals the r4 answer for the same base id (fence, `>>` lines, blank lines and
trailing spaces stripped)."""
import json, re, sys

r4_path, rft_path, tasks_path, out_path = sys.argv[1:5]

def norm(text):
    m = re.search(r"```[A-Za-z0-9_+-]*\n(.*?)```", text, re.S)
    body = m.group(1) if m else text
    lines = [l.rstrip() for l in body.splitlines()]
    return "\n".join(l for l in lines if l.strip() and not l.lstrip().startswith(">>"))

def answer(row):  # first assistant message: the program for the task
    return next(m["content"] for m in row["messages"] if m["role"] == "assistant")

r4 = [json.loads(l) for l in open(r4_path, encoding="utf-8")]
rft = [json.loads(l) for l in open(rft_path, encoding="utf-8")]
tasks = {t["id"]: t for t in (json.loads(l) for l in open(tasks_path, encoding="utf-8"))}

r4_code = {}
for r in r4:
    r4_code.setdefault(r["id"].split("+")[0], set()).add(norm(answer(r)))

kept, all_pass, dup, missing = [], 0, 0, 0
for r in rft:
    base = r["id"].split("+")[0]
    t = tasks.get(base)
    if t is None:
        missing += 1
        continue
    if t["n_pass"] >= t["n_samples"]:
        all_pass += 1
        continue
    if norm(answer(r)) in r4_code.get(base, ()):
        dup += 1
        continue
    r = {k: v for k, v in r.items() if k != "source"}
    kept.append(r)

ids = [r["id"] for r in r4 + kept]
assert len(ids) == len(set(ids)), "duplicate ids"
with open(out_path, "w", encoding="utf-8", newline="\n") as f:
    for r in r4 + kept:
        f.write(json.dumps(r, ensure_ascii=False) + "\n")
print("r4 rows %d, rft rows %d: kept %d, dropped all-pass %d, duplicate of r4 %d, no task state %d; total %d"
      % (len(r4), len(rft), len(kept), all_pass, dup, missing, len(r4) + len(kept)))
