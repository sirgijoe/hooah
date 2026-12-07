"""Harvest genuine HUA_FAIL and TEST_FAIL failures from train_2 and build multi-turn repair SFT rows."""
import argparse
import collections
import json
import os
import random
import re
import shutil
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(os.path.dirname(SCRIPT_DIR))
sys.path.insert(0, SCRIPT_DIR)
import eval_val104 as ev  # noqa: E402

TRAIN_2 = os.path.join(REPO_ROOT, "training", "data", "hooah_train_2.jsonl")
VAL_2 = os.path.join(REPO_ROOT, "training", "data", "hooah_val_2.jsonl")
OUT_REPAIR = os.path.join(REPO_ROOT, "training", "data", "hooah_repair_only.jsonl")
OUT_ROWS = os.path.join(REPO_ROOT, "training", "data", "hooah_train_3.jsonl")
REPAIR_WORK = os.path.join(REPO_ROOT, "build", "repair_harvest")


def init_work_dir():
    ev.WORK_DIR = REPAIR_WORK
    for d in ("hua", "c", "obj", "bin"):
        os.makedirs(os.path.join(REPAIR_WORK, d), exist_ok=True)
    rt_obj = os.path.join(REPAIR_WORK, "hua_rt.obj")
    if not os.path.exists(rt_obj):
        import subprocess
        r = subprocess.run(
            ["cl", "/nologo", "/W0", "/O2", "/std:c11", f"/I{ev.RT_DIR}", "/c", os.path.join(ev.RT_DIR, "hua_rt.c"), f"/Fo:{rt_obj}"],
            capture_output=True,
            text=True,
        )
        if r.returncode != 0:
            raise RuntimeError(f"Failed compiling hua_rt.c: {r.stdout}\n{r.stderr}")


def format_test_fail_detail(hua_src: str, detail: str) -> str:
    m = re.search(r"line\s+(\d+)", detail)
    if m:
        ln_no = int(m.group(1))
        lines = hua_src.splitlines()
        if 1 <= ln_no <= len(lines):
            src_line = lines[ln_no - 1].strip()
            if src_line.startswith(">>"):
                return f"{detail} ({src_line})"
    return detail


def select_candidates(train_rows: list, max_base_chars: int = 5200, seed: int = 42) -> list:
    buckets = collections.defaultdict(list)
    for r in train_rows:
        tot = sum(len(m["content"]) for m in r["messages"])
        if tot > max_base_chars:
            continue
        pref = r["id"].split("-")[1] if "-" in r["id"] else "other"
        buckets[pref].append(r)
    rng = random.Random(seed)
    for k in buckets:
        rng.shuffle(buckets[k])
    # Interleave buckets prioritizing work, programs, text, data, files, fixes
    order = ["work", "programs", "text", "data", "files", "fixes", "model", "examples", "conformance_s2"]
    ordered = []
    idx = 0
    while True:
        added = False
        for k in order:
            if idx < len(buckets[k]):
                ordered.append(buckets[k][idx])
                added = True
        if not added:
            break
        idx += 1
    return ordered


def make_repair_row(base_row: dict, failed_reply: str, err_kind: str, err_detail: str, tag: str) -> dict:
    repair_prompt = (
        f"Your Hooah code failed self-check ({err_kind}):\n{err_detail[:600]}\n\n"
        "Fix the code carefully (check loop bounds, edge cases, exact field/rule names, and valid Hooah syntax) "
        "and reply with the full corrected file in one ```hua fenced block and nothing else."
    )
    sys_msg, user_msg, ref_msg = base_row["messages"]
    msgs = [
        sys_msg,
        user_msg,
        {"role": "assistant", "content": failed_reply.strip()},
        {"role": "user", "content": repair_prompt},
        ref_msg,
    ]
    return {
        "id": f"{base_row['id']}__repair_{tag}",
        "messages": msgs,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--max-tasks", type=int, default=360)
    ap.add_argument("--max-repairs", type=int, default=240)
    ap.add_argument("--model-a", default="hooah-qwen3.5:4b-1")
    ap.add_argument("--model-b", default="hooah-qwen3.5:9b-1")
    ap.add_argument("--temp-a", type=float, default=0.3)
    ap.add_argument("--temp-b", type=float, default=0.4)
    args = ap.parse_args()

    init_work_dir()
    train_rows = [json.loads(l) for l in open(TRAIN_2, encoding="utf-8")]
    val_ids = {json.loads(l)["id"] for l in open(VAL_2, encoding="utf-8")}
    assert not ({r["id"] for r in train_rows} & val_ids), "Train/val overlap detected!"

    candidates = select_candidates(train_rows)[: args.max_tasks]
    print(f"Loaded {len(train_rows)} train_2 rows, {len(candidates)} candidate tasks selected.")

    # Resume support if OUT_REPAIR exists and not empty
    existing = {}
    if os.path.exists(OUT_REPAIR):
        with open(OUT_REPAIR, encoding="utf-8") as f:
            for ln in f:
                if ln.strip():
                    obj = json.loads(ln)
                    existing[obj["id"]] = obj
    print(f"Existing repair rows: {len(existing)}")

    repairs = list(existing.values())
    counts = collections.Counter()
    split_mid = len(candidates) // 2
    schedule = [
        ("4b", args.model_a, args.temp_a, candidates[:split_mid]),
        ("9b", args.model_b, args.temp_b, candidates[split_mid:]),
    ]

    with open(OUT_REPAIR, "a", encoding="utf-8", newline="\n") as out_f:
        for tag, model_name, temp, batch in schedule:
            if len(repairs) >= args.max_repairs:
                break
            print(f"--- Harvesting with {model_name} (temp={temp}, tasks={len(batch)}) ---")
            for idx, row in enumerate(batch):
                if len(repairs) >= args.max_repairs:
                    break
                rep_id = f"{row['id']}__repair_{tag}"
                if rep_id in existing:
                    continue

                msgs = row["messages"][:-1]
                ref_code = ev.extract_hua(row["messages"][-1]["content"])
                req_rules = ev.extract_required_rules(msgs[-1]["content"])

                try:
                    reply, dt = ev.query_ollama(model_name, msgs, temperature=temp, seed=300 + idx)
                except Exception as e:
                    print(f"[{tag} {idx+1}/{len(batch)}] {row['id']}: OLLAMA_ERR {e}", flush=True)
                    continue

                attempt_code = ev.extract_hua(reply)
                if not attempt_code.strip() or "<think>" in reply or "</think>" in reply:
                    continue

                stem = f"{tag}_{idx:04d}"
                st, det = ev.compile_and_test_hua(stem + "_self", attempt_code, require_tests=False)
                err_kind, err_detail = "", ""
                if st in ("HUA_FAIL", "CL_FAIL"):
                    err_kind, err_detail = st, det
                elif st == "TEST_FAIL":
                    err_kind, err_detail = st, format_test_fail_detail(attempt_code, det)
                elif st in ("PASS", "NO_TESTS"):
                    short_g, stand_g = ev.extract_oracle_tests(ref_code, req_rules)
                    if short_g or stand_g:
                        spliced = ev.splice_oracle_tests(attempt_code, short_g, stand_g)
                        ost, odet = ev.compile_and_test_hua(stem + "_ora", spliced, require_tests=True)
                        if ost in ("HUA_FAIL", "TEST_FAIL"):
                            err_kind = ost
                            err_detail = format_test_fail_detail(spliced, odet) if ost == "TEST_FAIL" else odet
                if not err_kind:
                    continue

                # Verify reference passes before trusting turn-2 ground truth
                ref_st, ref_det = ev.compile_and_test_hua(stem + "_ref", ref_code, require_tests=False)
                if ref_st != "PASS":
                    continue

                formatted_reply = f"```hua\n{attempt_code.strip()}\n```"
                rep_row = make_repair_row(row, formatted_reply, err_kind, err_detail, tag)
                tot_chars = sum(len(m["content"]) for m in rep_row["messages"])
                if tot_chars > 10500:
                    continue

                repairs.append(rep_row)
                existing[rep_id] = rep_row
                counts[err_kind] += 1
                out_f.write(json.dumps(rep_row, ensure_ascii=False) + "\n")
                out_f.flush()
                if len(repairs) % 10 == 0 or len(repairs) <= 5:
                    print(
                        f"[{tag} {idx+1}/{len(batch)}] harvested={len(repairs)} "
                        f"({dict(counts)}) latest={row['id']} [{err_kind}] {dt:.1f}s",
                        flush=True,
                    )

    # Combine train_2 + unique repair rows into OUT_ROWS
    all_rows = list(train_rows) + repairs
    rng = random.Random(23)
    rng.shuffle(all_rows)
    with open(OUT_ROWS, "w", encoding="utf-8", newline="\n") as f:
        for r in all_rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")

    print(f"DONE: base={len(train_rows)} + repairs={len(repairs)} -> total={len(all_rows)} written to {OUT_ROWS}")
    print(f"Repair breakdown: {dict(counts)}")


if __name__ == "__main__":
    main()
