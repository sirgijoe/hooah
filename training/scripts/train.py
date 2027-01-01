#!/usr/bin/env python3
"""Fine-tune a Qwen3.5 model on Hooah chat data with Unsloth (bf16 LoRA), then export GGUF.

    python train.py --model 4b --data ~/hooah-train/data/hooah-pilot-nofm-100.jsonl --name hooah-4b-nofm-100
    python train.py --self-test --data FILE.jsonl      (no GPU, no unsloth: only checks the data file)

Follows the Unsloth notes: bf16 LoRA (never 4-bit), "unsloth" gradient checkpointing,
adamw_8bit, a "text" column made with the tokenizer's own chat template.

LoRA targets: the MLP and full-attention projections (q/k/v/o/gate/up/down) plus, found at run
time, the Gated DeltaNet (linear-attention) projections of Qwen3.5's hybrid layers
(in_proj_qkv, in_proj_z, out_proj). MoE models (--model 35b) also get adapters on the fused expert
weights (gate_up_proj, down_proj); the run stops if none were created. The final list and the module counts are logged and kept in
run.json. After training the adapter is merged to 16-bit (out/NAME/merged16, for vLLM) and
exported as GGUF (for Ollama).
"""
import argparse
import glob
import json
import os
import random
import shutil
import statistics
import sys
import tempfile
import time

MODEL_IDS = {
    "4b": "unsloth/Qwen3.5-4B",
    "9b": "unsloth/Qwen3.5-9B",
    "27b": "unsloth/Qwen3.5-27B",
    "35b": "unsloth/Qwen3.5-35B-A3B",  # MoE (3B active): experts are fused 3-D parameters, see moe_expert_names()
}
HOME = os.path.expanduser("~/hooah-train")

# LoRA target names. BASE: the full-attention and MLP projections (the original list).
# LINEAR_ATTN_CANDIDATES: projection names of linear-attention (Gated DeltaNet) layers; the ones
# that exist in the loaded model are added. in_proj_b / in_proj_a (one output per head, tiny)
# are deliberately left out. The names were read from the transformers Qwen3.5 file (in an audit
# note that is no longer in the repository); whether they exist is checked on the loaded model.
BASE_LORA_TARGETS = ["q_proj", "k_proj", "v_proj", "o_proj", "gate_proj", "up_proj", "down_proj"]
LINEAR_ATTN_CANDIDATES = ["in_proj_qkv", "in_proj_z", "out_proj", "in_proj_qkvz", "kv_a_proj_with_mqa", "kv_b_proj"]


def die(msg):
    print("\nERROR: " + msg, file=sys.stderr)
    sys.exit(1)


# ---------------------------------------------------------------- data (no heavy imports)

def load_rows(path):
    if not os.path.isfile(path):
        die("data file not found: %s" % path)
    rows = []
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            line = line.strip()
            if not line:
                continue
            try:
                rows.append((n, json.loads(line)))
            except ValueError as e:
                die("%s line %d is not valid JSON: %s" % (path, n, e))
    if not rows:
        die("%s has no examples" % path)
    return rows


def check_row(row):
    """Return a problem text for one parsed line, or None when it is fine."""
    if not isinstance(row, dict) or not isinstance(row.get("id"), str) or not row["id"]:
        return 'needs a string "id"'
    ms = row.get("messages")
    if not isinstance(ms, list) or len(ms) < 2:
        return '"messages" must be a list of at least 2'
    for m in ms:
        if not isinstance(m, dict) or m.get("role") not in ("system", "user", "assistant"):
            return "a message has a role that is not system/user/assistant"
        if not isinstance(m.get("content"), str) or not m["content"].strip():
            return "a message has empty or non-text content"
    roles = [m["role"] for m in ms]
    body = roles[1:] if roles[0] == "system" else roles
    if "system" in body:
        return "a system message after the first message"
    for i, r in enumerate(body):
        if r != ("user" if i % 2 == 0 else "assistant"):
            return "roles do not alternate user/assistant: %s" % "/".join(roles)
    if roles[-1] != "assistant":
        return "does not end with an assistant message"
    return None


def validate(rows, path):
    bad, ids, shapes = [], set(), {}
    longest = 0
    for n, row in rows:
        why = check_row(row)
        if why is None:
            if row["id"] in ids:
                why = "duplicate id %s" % row["id"]
            ids.add(row["id"])
        if why:
            bad.append((n, why))
            continue
        shape = "+".join(m["role"][0] for m in row["messages"])
        shapes[shape] = shapes.get(shape, 0) + 1
        longest = max(longest, sum(len(m["content"]) for m in row["messages"]))
    return bad, shapes, longest


def group_of(row_id):
    """Program id of a row id: 'data-573+t308' and 'data-573+fix' both belong to 'data-573'."""
    base = row_id.split("+", 1)[0]
    return base.split("__repair", 1)[0]  # a __repair_Nb row belongs to the same program as its original


def split_rows(rows, val_frac, val_seed):
    """Deterministic train/validation split of [(line_no, row)] by program id.

    Pure function. All rows sharing a program id (the program, its +fix rows, planted
    +pNNN/+tNNN/+fNNN/+nNNN/+hNNN rows) go to the same side. About val_frac of the
    GROUPS are validation (at least one, and never all, when val_frac > 0 and there are
    2+ groups). Returns (train_rows, val_rows), each in the original order.
    """
    if not val_frac or val_frac <= 0:
        return list(rows), []
    groups = sorted({group_of(r["id"]) for _, r in rows})
    if len(groups) < 2:
        return list(rows), []
    rng = random.Random(val_seed)
    order = list(groups)
    rng.shuffle(order)
    n_val = min(len(groups) - 1, max(1, int(round(len(groups) * val_frac))))
    val_groups = set(order[:n_val])
    train = [x for x in rows if group_of(x[1]["id"]) not in val_groups]
    val = [x for x in rows if group_of(x[1]["id"]) in val_groups]
    return train, val


def discover_lora_targets(linears):
    """Choose LoRA target names from the loaded model's Linear modules. Pure function.

    linears: [(full module name, leaf name)] of every Linear-like module. Returns
    (names, info): names = BASE_LORA_TARGETS that exist, then the linear-attention candidates that
    exist (in the language model, not a vision tower); info has the per-name counts, the names added
    beyond the base list, the base names missing, and the count of candidate modules skipped
    because they sit in a vision/audio tower.
    """
    def is_tower(full):
        low = full.lower()
        return (any(t in low for t in ("visual", "vision", "audio", "image_encoder"))
                or low.startswith("mtp.") or ".mtp." in low)  # Qwen4's multi-token-prediction head is not trained

    counts, skipped_tower = {}, 0
    for full, leaf in linears:
        if leaf in BASE_LORA_TARGETS + LINEAR_ATTN_CANDIDATES:
            if is_tower(full):
                skipped_tower += 1
                continue
            counts[leaf] = counts.get(leaf, 0) + 1
    base = [n for n in BASE_LORA_TARGETS if counts.get(n)]
    extra = [n for n in LINEAR_ATTN_CANDIDATES if counts.get(n) and n not in base]
    return base + extra, {"counts": counts, "added": extra,
                          "base_missing": [n for n in BASE_LORA_TARGETS if not counts.get(n)],
                          "skipped_in_vision_tower": skipped_tower}


def moe_expert_names(named_params):
    """Names of fused MoE expert weights (3-D parameters under ".experts."), e.g. gate_up_proj and
    down_proj of Qwen3.5-35B-A3B. They are parameters, not Linear modules, so discover_lora_targets
    cannot see them. named_params: [(full name, ndim)]. Returns a sorted list of leaf names."""
    return sorted({n.rsplit(".", 1)[-1] for n, nd in named_params
                   if ".experts." in n and nd == 3 and not n.startswith("mtp.") and ".mtp." not in n})


def check_lora_discovery():
    """Self-test of discover_lora_targets on a Qwen3.5-shaped list. Returns a list of problems."""
    problems = []
    lm = "model.language_model.layers.%d."
    lin = []
    for i in range(4):
        pre = lm % i
        if i % 4 == 3:  # full attention layer
            lin += [(pre + "self_attn." + n, n) for n in ("q_proj", "k_proj", "v_proj", "o_proj")]
        else:  # Gated DeltaNet layer
            lin += [(pre + "linear_attn." + n, n) for n in ("in_proj_qkv", "in_proj_z", "in_proj_b", "in_proj_a", "out_proj")]
        lin += [(pre + "mlp." + n, n) for n in ("gate_proj", "up_proj", "down_proj")]
    lin += [("model.visual.blocks.0.attn.out_proj", "out_proj"), ("lm_head", "lm_head")]
    names, info = discover_lora_targets(lin)
    want = BASE_LORA_TARGETS + ["in_proj_qkv", "in_proj_z", "out_proj"]
    if names != want:
        problems.append("lora discovery gave %s, wanted %s" % (names, want))
    if info["counts"].get("out_proj") != 3 or info["skipped_in_vision_tower"] != 1:
        problems.append("lora discovery counted %s / skipped %s" % (info["counts"], info["skipped_in_vision_tower"]))
    names2, info2 = discover_lora_targets([("m.layers.0.self_attn.q_proj", "q_proj")])
    if names2 != ["q_proj"] or "down_proj" not in info2["base_missing"]:
        problems.append("lora discovery on a plain model gave %s" % names2)
    return problems


def self_test(path, val_frac=0.05, val_seed=23, max_seq_length=None):
    rows = load_rows(path)
    bad, shapes, longest = validate(rows, path)
    print("file: %s" % path)
    print("examples: %d, bad: %d" % (len(rows), len(bad)))
    print("shapes (s=system u=user a=assistant): %s" % ", ".join("%s x%d" % kv for kv in sorted(shapes.items())))
    print("longest example: %d characters" % longest)
    for n, why in bad[:20]:
        print("  line %d: %s" % (n, why))
    if not bad and val_frac > 0:
        tr, va = split_rows(rows, val_frac, val_seed)
        both = {group_of(r["id"]) for _, r in tr} & {group_of(r["id"]) for _, r in va}
        print("split (val-frac %g, seed %d): train %d, validation %d, program ids on both sides: %d"
              % (val_frac, val_seed, len(tr), len(va), len(both)))
    problems = check_export_helpers() + check_lora_discovery()
    print("modelfile, cleanup and lora-target checks: %s" % ("FAILED" if problems else "ok"))
    for why in problems:
        print("  " + why)
    mask_problems, mask_note = check_masking(rows if not bad else [], max_seq_length)
    print("last-assistant-turn masking checks: %s" % ("FAILED" if mask_problems else "ok"))
    print("  " + mask_note)
    for why in mask_problems:
        print("  " + why)
    failed = bool(bad or problems or mask_problems)
    print("SELF-TEST " + ("FAILED" if failed else "OK"))
    return 1 if failed else 0


def check_export_helpers():
    """Exercise modelfile_text and cleanup_export on a temporary folder. Returns a list of problems."""
    problems = []
    text = modelfile_text("x", "A.Q4_K_M.gguf")
    lines = text.splitlines()
    if "FROM ./gguf/A.Q4_K_M.gguf" not in lines:
        problems.append("Modelfile has no FROM line")
    for line in MODELFILE_LINES.splitlines():
        if lines.count(line) != 1:
            problems.append("Modelfile line not found exactly once: %s" % line)
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "out")
        gdir = os.path.join(out, "gguf")
        sib = os.path.join(out, "gguf_gguf")
        os.makedirs(os.path.join(gdir, ".cache", "x"))
        os.makedirs(sib)
        for name in ("A.Q4_K_M.gguf", "A.Q8_0.gguf", "A.BF16.gguf", "tokenizer.json", "config.json"):
            with open(os.path.join(gdir, name), "w") as f:
                f.write("x")
        with open(os.path.join(gdir, ".cache", "x", "y"), "w") as f:
            f.write("x")
        cleanup_export(gdir, sib, ["q4_k_m", "q8_0"])
        left = sorted(os.listdir(gdir))
        if left != ["A.Q4_K_M.gguf", "A.Q8_0.gguf"]:
            problems.append("cleanup left %s" % left)
        if os.path.exists(sib):
            problems.append("cleanup left the empty gguf_gguf folder")
        # No wanted file present: nothing may be removed.
        os.remove(os.path.join(gdir, "A.Q4_K_M.gguf"))
        os.remove(os.path.join(gdir, "A.Q8_0.gguf"))
        with open(os.path.join(gdir, "A.BF16.gguf"), "w") as f:
            f.write("x")
        with open(os.path.join(gdir, "config.json"), "w") as f:
            f.write("x")
        cleanup_export(gdir, sib, ["q4_k_m"])
        if sorted(os.listdir(gdir)) != ["A.BF16.gguf", "config.json"]:
            problems.append("cleanup removed files although no wanted .gguf was present")
        # A missing folder must not raise.
        try:
            cleanup_export(os.path.join(tmp, "nope"), os.path.join(tmp, "nope_gguf"), ["q4_k_m"])
        except Exception as e:
            problems.append("cleanup raised on a missing folder: %s" % e)
    return problems


# ---------------------------------------------------------------- arguments

def parse_args():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--model", choices=sorted(MODEL_IDS), help="4b, 9b, 27b or 35b (35B-A3B MoE)")
    p.add_argument("--model-id", help="Hugging Face id; overrides --model")
    p.add_argument("--qlora", action="store_true",
                   help="load the base in 4-bit (QLoRA) instead of bf16: only when bf16 does not fit in VRAM "
                        "(e.g. 9B on a 12 GB card). The Unsloth notes prefer bf16 for Qwen3.5; results are a lower bound.")
    p.add_argument("--data", required=True, help="JSONL file")
    p.add_argument("--name", help="output folder name: ~/hooah-train/out/NAME")
    p.add_argument("--epochs", type=float, default=3)
    p.add_argument("--lr", type=float, default=2e-4)
    p.add_argument("--lora-r", "--rank", dest="rank", type=int, default=None, help="LoRA rank (default 16)")
    p.add_argument("--lora-alpha", "--alpha", dest="alpha", type=int, default=None,
                   help="LoRA alpha (default 2 x rank when --lora-r is given, else 16)")
    p.add_argument("--batch", type=int, default=2)
    p.add_argument("--grad-accum", type=int, default=4)
    p.add_argument("--max-steps", type=int, default=None, help="overrides --epochs (smoke run)")
    p.add_argument("--max-seq-length", type=int,
                   help="cap rendered sequence length by trimming older tokens from over-length rows")
    p.add_argument("--cuda-memory-limit-mib", type=int,
                   help="limit this process's PyTorch CUDA allocator to this many MiB per GPU")
    p.add_argument("--resume-from-checkpoint", help="resume a Hooah Trainer checkpoint into a new --name output folder")
    p.add_argument("--seed", type=int, default=3407)
    p.add_argument("--val-frac", type=float, default=0.05,
                   help="fraction of program ids held out for validation; 0 = no validation, no early stop (old behaviour)")
    p.add_argument("--val-seed", type=int, default=23, help="seed for the train/validation split")
    p.add_argument("--eval-steps", type=int, default=50, help="evaluate (and checkpoint) every N optimizer steps")
    p.add_argument("--patience", type=int, default=3, help="stop after this many evals without improvement of --min-delta")
    p.add_argument("--min-delta", type=float, default=0.0005, help="smallest eval_loss drop that counts as improvement")
    p.add_argument("--gguf", default="q4_k_m,q8_0", help="comma list of quantizations; empty to skip")
    p.add_argument("--no-merge", action="store_true", help="skip the merged 16-bit export (out/NAME/merged16, used by vLLM)")
    p.add_argument("--no-unsloth", action="store_true", help="use standard transformers + peft without Unsloth patches")
    p.add_argument("--trust-remote-code", action="store_true", help="allow remote modeling code from Hugging Face (auto-enabled for DeepSeek)")
    p.add_argument("--keep-intermediate", action="store_true", help="keep merged weights / f16 files made during GGUF export")
    p.add_argument("--allow-mask-fallback", action="store_true",
                   help="if the final-assistant-turn masking cannot be set up, train on ALL assistant turns (or the full text) instead of "
                        "stopping. Without it train.py never falls back: rows that cannot be masked are dropped and listed in run.json")
    p.add_argument("--max-drop-frac", type=float, default=0.02,
                   help="stop if more than this share of the rows cannot be masked (default 0.02): that means a systematic problem")
    p.add_argument("--self-test", action="store_true", help="only validate --data (no GPU, no unsloth)")
    a = p.parse_args()
    a.rank_given = a.rank is not None
    if a.rank is None:
        a.rank = 16
    a.alpha_source = "given" if a.alpha is not None else ("2 x rank (--lora-r was given)" if a.rank_given else "default 16")
    if a.alpha is None:
        a.alpha = 2 * a.rank if a.rank_given else 16
    if not 0 <= a.val_frac < 1:
        p.error("--val-frac must be at least 0 and below 1")
    if a.eval_steps < 1 or a.patience < 1:
        p.error("--eval-steps and --patience must be at least 1")
    if a.max_seq_length is not None and a.max_seq_length < 2:
        p.error("--max-seq-length must be at least 2")
    if a.cuda_memory_limit_mib is not None and a.cuda_memory_limit_mib < 1:
        p.error("--cuda-memory-limit-mib must be positive")
    if a.self_test:
        return a
    if not (a.model or a.model_id):
        p.error("give --model 4b|9b|27b (or --model-id)")
    if not a.name:
        p.error("--name is required")
    a.hf_id = a.model_id or MODEL_IDS[a.model]
    a.gguf_list = [q.strip() for q in a.gguf.split(",") if q.strip()]
    a.out = os.path.join(HOME, "out", a.name)
    return a


# ---------------------------------------------------------------- helpers using the tokenizer

def render(tok, messages, generation=False):
    """Chat template text. Thinking is switched off; says so if the template ignores that."""
    try:
        return tok.apply_chat_template(messages, tokenize=False, add_generation_prompt=generation, enable_thinking=False)
    except TypeError as e:
        if not render.noted:
            print("NOTE: the chat template rejected enable_thinking (%s: %s); using it without that argument." % (type(e).__name__, e))
            render.noted = True
        return tok.apply_chat_template(messages, tokenize=False, add_generation_prompt=generation)


render.noted = False


def response_markers(tok):
    """Work out the user-turn and assistant-turn marker strings from the template's own output."""
    u1, a1, u2, a2 = "UUUU1", "AAAA1", "UUUU2", "AAAA2"
    t = render(tok, [{"role": "user", "content": u1}, {"role": "assistant", "content": a1},
                     {"role": "user", "content": u2}, {"role": "assistant", "content": a2}])
    for s in (u1, a1, u2, a2):
        if t.count(s) != 1:
            return None
    eos = getattr(tok, "eos_token", None) or ""

    def after_eos(seg):
        if eos and eos in seg:
            seg = seg.split(eos)[-1]
        return seg.lstrip("\n")

    inst = after_eos(t[t.index(a1) + len(a1): t.index(u2)])
    r1 = t[t.index(u1) + len(u1): t.index(a1)]
    r2 = t[t.index(u2) + len(u2): t.index(a2)]
    n = 0
    while n < min(len(r1), len(r2)) and r1[n] == r2[n]:
        n += 1
    resp = after_eos(r1[:n])
    if not inst.strip() or not resp.strip():
        return None
    return inst, resp


def final_response_start(text, messages, resp_marker):
    """Character index in the rendered text where the LAST assistant response begins.

    Pure function. Found with the template's own assistant start marker (the last one in the
    text). Raises ValueError when the marker is missing, when the final assistant content is
    not in the text after it, or (multi-turn rows) when the first assistant answer is not
    wholly before it.
    """
    i = text.rfind(resp_marker)
    if i < 0:
        raise ValueError("assistant marker %r not found in the rendered text" % resp_marker)
    start = i + len(resp_marker)
    assistants = [m["content"].strip() for m in messages if m["role"] == "assistant"]
    if not assistants or assistants[-1] not in text[start:]:
        raise ValueError("the final assistant answer is not after the last assistant marker")
    if len(assistants) > 1:
        j = text.find(assistants[0])
        if j < 0 or j + len(assistants[0]) > start:
            raise ValueError("the first assistant answer is not wholly before the final assistant turn")
    return start


def labels_from_offsets(input_ids, offsets, start_char):
    """labels = token id for tokens that overlap text[start_char:], else -100. Pure function."""
    return [t if hi > start_char else -100 for t, (lo, hi) in zip(input_ids, offsets)]


def build_example(tok, messages, resp_marker):
    """Tokenise one row: {"input_ids", "attention_mask", "labels"}.

    Only the final assistant turn is trained (its tokens up to and including the end of the
    text); system, user and earlier assistant turns get -100. Single-turn rows end up with the
    same labels train_on_responses_only gives. Raises ValueError when the row cannot be masked.
    """
    text = render(tok, messages)
    start = final_response_start(text, messages, resp_marker)
    enc = tok(text, add_special_tokens=False, return_offsets_mapping=True)
    ids = list(enc["input_ids"])
    offs = [tuple(o) for o in enc["offset_mapping"]]
    labels = labels_from_offsets(ids, offs, start)
    kept = sum(1 for x in labels if x != -100)
    if kept == 0 or kept == len(ids):
        raise ValueError("masking kept %d of %d tokens" % (kept, len(ids)))
    return {"input_ids": ids, "attention_mask": [1] * len(ids), "labels": labels}


FORBIDDEN_TOKENS = ("<think>", "</think>", "<|im_start|>", "<|im_end|>", "<|endoftext|>")   # same list as corpus/tools/check_rows.py


def forbidden_hits(messages):
    """The think tags / chat-template tokens that appear literally in a row's message text (sorted)."""
    text = "\n".join(m["content"] for m in messages)
    return [t for t in FORBIDDEN_TOKENS if t in text]


def cap_example(example, max_seq_length):
    """Keep the latest context and final response together, with their labels aligned."""
    if max_seq_length is None or len(example["input_ids"]) <= max_seq_length:
        return example
    return {key: tokens[-max_seq_length:] for key, tokens in example.items()}


def mask_rows(tok, rows, marker, max_seq_length=None):
    """Build the masked examples for (line number, row) pairs one by one.

    Returns (examples, kept_rows, dropped): `examples[i]` belongs to `kept_rows[i]`; `dropped` is a list of
    (row id, reason) for every row that cannot be masked. A row holding a literal think tag or chat-template
    token is dropped before tokenising (the template rewrites think blocks, so the masker cannot find the
    answer reliably, and a literal <|im_end|> would be a real special token). Pure given the tokenizer.
    """
    examples, kept, dropped = [], [], []
    for n, r in rows:
        hits = forbidden_hits(r["messages"])
        if hits:
            dropped.append((r["id"], "literal %s in the row text" % " and ".join(hits)))
            continue
        try:
            example = build_example(tok, r["messages"], marker)
            examples.append(cap_example(example, max_seq_length))
            kept.append((n, r))
        except Exception as e:
            dropped.append((r["id"], "%s: %s" % (type(e).__name__, e)))
    return examples, kept, dropped


def pad_batch(features, pad_id):
    """Pad a list of build_example dicts to the longest; returns plain lists. Pure function."""
    n = max(len(f["input_ids"]) for f in features)
    out = {"input_ids": [], "attention_mask": [], "labels": []}
    for f in features:
        ids = list(f["input_ids"])
        mask = list(f["attention_mask"]) if "attention_mask" in f else [1] * len(ids)
        k = n - len(ids)
        out["input_ids"].append(ids + [pad_id] * k)
        out["attention_mask"].append(mask + [0] * k)
        out["labels"].append(list(f["labels"]) + [-100] * k)
    return out


def make_collator(pad_id):
    def collate(features):
        import torch
        b = pad_batch(features, pad_id)
        return {k: torch.tensor(v, dtype=torch.long) for k, v in b.items()}
    return collate


class FakeTokenizer:
    """Offline stand-in for the self-test: ChatML-style template (the think block only on the
    last assistant turn, like Qwen3.5) and a regex tokenizer that reports offsets."""
    eos_token = "<|im_end|>"
    pat = None

    def apply_chat_template(self, messages, tokenize=False, add_generation_prompt=False, enable_thinking=True):
        out = ""
        last_a = max(i for i, m in enumerate(messages) if m["role"] == "assistant") if any(m["role"] == "assistant" for m in messages) else -1
        for i, m in enumerate(messages):
            body = m["content"].strip()
            if m["role"] == "assistant" and i == last_a:
                body = "<think>\n\n</think>\n\n" + body
            out += "<|im_start|>%s\n%s<|im_end|>\n" % (m["role"], body)
        if add_generation_prompt:
            out += "<|im_start|>assistant\n"
        return out

    def __call__(self, text, add_special_tokens=False, return_offsets_mapping=False):
        import re
        if FakeTokenizer.pat is None:
            FakeTokenizer.pat = re.compile(r"<\|[a-z_]+\|>|\w+|\s|[^\w\s]")
        ms = list(FakeTokenizer.pat.finditer(text))
        return {"input_ids": [hash(m.group()) % 100000 + 1 for m in ms],
                "offset_mapping": [m.span() for m in ms]}


def _trained_chars(tok, messages, marker):
    """(text, set of char positions trained) via the real build_example path."""
    ex = build_example(tok, messages, marker)
    text = render(tok, messages)
    enc = tok(text, add_special_tokens=False, return_offsets_mapping=True)
    cover = set()
    for lab, (lo, hi) in zip(ex["labels"], enc["offset_mapping"]):
        if lab != -100:
            cover.update(range(lo, hi))
    return text, cover, ex, enc


def check_masking(rows, max_seq_length=None):
    """Returns (problems, note). Uses the real tokenizer only if it is cached locally; else FakeTokenizer."""
    problems = []
    tok, note = None, ""
    try:
        from transformers import AutoTokenizer
        t = AutoTokenizer.from_pretrained(MODEL_IDS["4b"], local_files_only=True)
        tok = getattr(t, "tokenizer", t)
        note = "used the real Qwen3.5 tokenizer from the local cache"
    except Exception:
        tok = FakeTokenizer()
        note = ("no tokenizer available offline: used a FAKE ChatML template and regex tokenizer, so this checks the "
                "label-building logic only; the real tokenizer/template is checked when training starts")
    marks = response_markers(tok)
    if not marks:
        return ["could not derive the turn markers from the chat template"], note
    marker = marks[1]
    sysm = {"role": "system", "content": "SYS PROMPT"}
    five = [sysm, {"role": "user", "content": "Task: write f"},
            {"role": "assistant", "content": "```hua\nWRONG ANSWER one\n```"},
            {"role": "user", "content": "The Hooah checker found problems in your file: oops"},
            {"role": "assistant", "content": "```hua\nRIGHT ANSWER two\n```"}]
    try:
        text, cover, ex, enc = _trained_chars(tok, five, marker)
        w0 = text.index("WRONG ANSWER one")
        r0 = text.index("RIGHT ANSWER two")
        wrong_span = set(range(w0, w0 + len("WRONG ANSWER one")))
        right_span = set(range(r0, r0 + len("RIGHT ANSWER two")))
        if cover & wrong_span:
            problems.append("5-message row: the first (wrong) assistant answer has trained tokens")
        if not right_span <= cover:
            problems.append("5-message row: the last assistant answer is not fully trained")
        for needle in ("SYS PROMPT", "Task: write f", "checker found"):
            k = text.index(needle)
            if cover & set(range(k, k + len(needle))):
                problems.append("5-message row: prompt text %r is trained" % needle)
        if not text[:max(cover)+1].rstrip().endswith(("<|im_end|>", "\n")) and max(cover) + 1 < len(text) - 1:
            problems.append("5-message row: trained span does not run to the end of the text")
        # per token: nothing before the last assistant marker is trained
        start = final_response_start(text, five, marker)
        for lab, (lo, hi) in zip(ex["labels"], enc["offset_mapping"]):
            if hi <= start and lab != -100:
                problems.append("a token before the final response is trained")
                break
    except Exception as e:
        problems.append("5-message row failed: %s: %s" % (type(e).__name__, e))
    # single-turn row: whole answer trained, nothing else
    try:
        one = [sysm, {"role": "user", "content": "Task: write g"}, {"role": "assistant", "content": "```hua\nONLY ANSWER\n```"}]
        text, cover, ex, enc = _trained_chars(tok, one, marker)
        a0 = text.index("ONLY ANSWER")
        if not set(range(a0, a0 + len("ONLY ANSWER"))) <= cover:
            problems.append("single-turn row: the answer is not fully trained")
        if cover & set(range(0, text.index("<|im_start|>assistant"))):
            problems.append("single-turn row: prompt tokens are trained")
    except Exception as e:
        problems.append("single-turn row failed: %s: %s" % (type(e).__name__, e))
    # collator padding
    b = pad_batch([{"input_ids": [1, 2, 3], "attention_mask": [1, 1, 1], "labels": [-100, 2, 3]},
                   {"input_ids": [4], "attention_mask": [1], "labels": [4]}], 0)
    if b["labels"] != [[-100, 2, 3], [4, -100, -100]] or b["attention_mask"][1] != [1, 0, 0]:
        problems.append("pad_batch gave %s" % b)
    # the drop path: a row with literal think tags is dropped (and named), the others keep their masks
    try:
        good = {"id": "good-1", "messages": [sysm, {"role": "user", "content": "Task: write h"},
                                             {"role": "assistant", "content": "```hua\nfn h() -> Int\n    1\n```"}]}
        evil = {"id": "evil-1", "messages": [sysm, {"role": "user", "content": "Task: strip tags"},
                                             {"role": "assistant", "content": "```hua\nx = \"<think>\"\ny = \"</think>\"\n```"}]}
        exs, kept, dropped = mask_rows(tok, [(1, good), (2, evil), (3, dict(good, id="good-2"))], marker)
        if [d[0] for d in dropped] != ["evil-1"] or [r["id"] for _, r in kept] != ["good-1", "good-2"] or len(exs) != 2:
            problems.append("drop path: wanted evil-1 dropped and good-1, good-2 kept, got dropped %s kept %s" % (dropped, [r["id"] for _, r in kept]))
        elif "think" not in dropped[0][1]:
            problems.append("drop path: the reason for evil-1 does not name the think tag: %s" % dropped[0][1])
    except Exception as e:
        problems.append("drop path test failed: %s: %s" % (type(e).__name__, e))
    # every row of the data file, through the same path (a row holding a think tag or chat token is a failure here:
    # training would drop it, and the data file should never carry one)
    multi = ok = 0
    lengths = []
    for n, r in rows:
        hits = forbidden_hits(r["messages"])
        if hits:
            problems.append("data line %d (%s): literal %s in the row text; train.py would drop this row" % (n, r["id"], ", ".join(hits)))
            if len(problems) > 20:
                break
            continue
        try:
            ex = build_example(tok, r["messages"], marker)
            length = len(ex["input_ids"])
            lengths.append(length)
            capped = cap_example(ex, max_seq_length)
            if max_seq_length is not None:
                wanted = min(length, max_seq_length)
                if (any(capped[key] != values[-wanted:] for key, values in ex.items())
                        or all(label == -100 for label in capped["labels"][1:])):
                    raise ValueError("the length cap changed token alignment or removed supervision")
            ok += 1
            multi += sum(1 for m in r["messages"] if m["role"] == "assistant") > 1
        except Exception as e:
            problems.append("data line %d (%s): %s" % (n, r["id"], e))
            if len(problems) > 20:
                break
    if rows:
        note += "; data rows masked: %d of %d (%d multi-turn)" % (ok, len(rows), multi)
    if max_seq_length is not None and lengths:
        note += "\n  %s; cap %d trims %d row(s)" % (
            length_summary(lengths), max_seq_length, sum(n > max_seq_length for n in lengths))
    return problems, note


def length_summary(lengths):
    return "rendered tokens: longest %d, over 2048: %d, over 3072: %d" % (
        max(lengths), sum(n > 2048 for n in lengths), sum(n > 3072 for n in lengths))


def versions():
    import importlib.metadata as md
    out = {"python": sys.version.split()[0]}
    for pkg in ("torch", "transformers", "trl", "peft", "unsloth", "unsloth_zoo", "datasets", "bitsandbytes"):
        try:
            out[pkg] = md.version(pkg)
        except Exception:
            out[pkg] = None
    return out


def find_ggufs(root):
    return sorted(glob.glob(os.path.join(root, "**", "*.gguf"), recursive=True))


# The seven lines below are those of the stock Qwen3.5 model in Ollama, as seen with
# `ollama show --modelfile qwen3.5:9b` on 2026-11-27, EXCEPT presence_penalty: the stock
# value is 1.5, changed to 0 on 2026-11-29 because a presence penalty discourages repeating
# identifiers and keywords, which code does constantly (from a comparison note that is no
# longer in the repository). Edit them here if Ollama changes.
MODELFILE_LINES = """TEMPLATE {{ .Prompt }}
RENDERER qwen3.5
PARSER qwen3.5
PARAMETER top_k 20
PARAMETER top_p 0.95
PARAMETER presence_penalty 0
PARAMETER temperature 1"""

GEMMA4_MODELFILE_LINES = """TEMPLATE {{ .Prompt }}
RENDERER gemma4
PARSER gemma4
PARAMETER temperature 1
PARAMETER top_k 64
PARAMETER top_p 0.95"""

DEEPSEEK_V2_MODELFILE_LINES = """TEMPLATE \"\"\"{{- if .Messages }}<\uff5cbegin\u2581of\u2581sentence\uff5c>{{- $system := "" }}{{- range $i, $_ := .Messages }}{{- if eq .Role "system" }}{{- $system = printf "%s%s" $system .Content }}{{- else if eq .Role "user" }}{{- if $system }}{{ $system }}

{{ $system = "" }}{{- end }}User: {{ .Content }}

{{ if eq (len (slice $.Messages $i)) 1 }}Assistant:{{- end }}{{- else if eq .Role "assistant" }}Assistant: {{ .Content }}<\uff5cend\u2581of\u2581sentence\uff5c>{{- end }}{{- end }}{{- else }}{{- if .System }}{{ .System }}

{{ end }}{{- if .Prompt }}User: {{ .Prompt }}

{{ end }}Assistant:{{- end }}\"\"\"
PARAMETER stop "<\uff5cend\u2581of\u2581sentence\uff5c>"
PARAMETER stop "User:"
PARAMETER temperature 1"""


def tok_kw(hf_id):
    """Extra AutoTokenizer.from_pretrained arguments. Qwen4's main tokenizer is a custom tiktoken class;
    its repo ships a transformers-compatible one in the tokenizer-compat subfolder (the masker needs offsets)."""
    return {"subfolder": "tokenizer-compat"} if "qwen4" in (hf_id or "").lower() else {}


QWEN4_MODELFILE_LINES = """PARAMETER top_k 20
PARAMETER top_p 0.8
PARAMETER presence_penalty 0
PARAMETER temperature 0.7"""
# Ollama had no official Qwen4 renderer/parser when this was written (Dec 2026), so no RENDERER/PARSER/TEMPLATE
# lines are written here. Serve with `llama-server -m FILE.gguf --jinja --reasoning off` (the chat template is
# inside the GGUF), or add the right renderer lines once Ollama ships them.


def modelfile_text(name, gguf_basename, hf_id=""):
    """The whole Ollama Modelfile as a string."""
    low = (hf_id or name).lower()
    if "deepseek" in low:
        lines, ref = DEEPSEEK_V2_MODELFILE_LINES, "deepseek-coder-v2:16b"
    elif "gemma4" in low or "gemma-4" in low:
        lines, ref = GEMMA4_MODELFILE_LINES, "gemma4:12b"
    elif "qwen4" in low:
        lines, ref = QWEN4_MODELFILE_LINES, "a Qwen4 build once Ollama has one"
    else:
        lines, ref = MODELFILE_LINES, "qwen3.5:9b"
    return (
        "# Made by train.py for %s.\n"
        "# Run on the PC, in the folder holding this file and the gguf folder:\n"
        "#   ollama create %s -f Modelfile\n"
        "# If the tuned model answers strangely, compare with `ollama show --modelfile %s`.\n"
        "FROM ./gguf/%s\n"
        "%s\n" % (name, name, ref, gguf_basename, lines)
    )


def cleanup_export(gguf_dir, sibling_dir, wanted):
    """Tidy the GGUF export folder. Never raises; returns a list of messages.

    Does nothing unless a .gguf for a wanted quantization is there. Then it removes
    the other .gguf files and everything else in gguf_dir (merge leftovers, .cache),
    and the sibling folder (gguf_gguf) when it is empty.
    """
    msgs = []
    try:
        names = sorted(os.listdir(gguf_dir))
    except OSError as e:
        return ["cleanup skipped, cannot list %s: %s" % (gguf_dir, e)]

    def is_wanted(n):
        low = n.lower()
        return low.endswith(".gguf") and any(w in low for w in wanted)

    if not any(is_wanted(n) and os.path.isfile(os.path.join(gguf_dir, n)) for n in names):
        return ["cleanup skipped, no wanted .gguf file in %s" % gguf_dir]
    for n in names:
        if is_wanted(n):
            continue
        path = os.path.join(gguf_dir, n)
        try:
            if os.path.isdir(path) and not os.path.islink(path):
                shutil.rmtree(path)
            else:
                os.remove(path)
            msgs.append("removed %s" % n)
        except OSError as e:
            msgs.append("could not remove %s: %s" % (n, e))
    try:
        if os.path.isdir(sibling_dir) and not os.listdir(sibling_dir):
            os.rmdir(sibling_dir)
            msgs.append("removed empty folder %s" % os.path.basename(sibling_dir))
    except OSError as e:
        msgs.append("could not remove %s: %s" % (sibling_dir, e))
    return msgs


# ---------------------------------------------------------------- main training

def main():
    a = parse_args()
    if a.self_test:
        sys.exit(self_test(a.data, a.val_frac, a.val_seed, a.max_seq_length))

    t_start = time.time()
    rows = load_rows(a.data)
    bad, shapes, _ = validate(rows, a.data)
    if bad:
        die("%d bad line(s) in %s, first: line %d: %s (run with --self-test for the list)" % (len(bad), a.data, bad[0][0], bad[0][1]))
    if a.resume_from_checkpoint:
        a.resume_from_checkpoint = os.path.abspath(os.path.expanduser(a.resume_from_checkpoint))
        for filename in ("trainer_state.json", "optimizer.pt", "scheduler.pt", "rng_state.pth", "adapter_model.safetensors"):
            if not os.path.isfile(os.path.join(a.resume_from_checkpoint, filename)):
                die("resume checkpoint %s is missing %s" % (a.resume_from_checkpoint, filename))
        if os.path.exists(a.out):
            die("use a new --name to resume without overwriting the previous output: %s already exists" % a.out)
    os.makedirs(a.out, exist_ok=True)
    log_path = os.path.join(a.out, "train.log")
    logf = open(log_path, "a", encoding="utf-8")

    def say(msg):
        print(msg, flush=True)
        logf.write(msg + "\n")
        logf.flush()

    say("== %s: %s on %s (%d examples) ==" % (a.name, a.hf_id, a.data, len(rows)))
    if a.resume_from_checkpoint:
        say("resuming training state from %s; best checkpoint selection starts with the next evaluation" % a.resume_from_checkpoint)
    old_trainer = os.path.join(a.out, "trainer")
    old_run = os.path.join(a.out, "run.json")
    if os.path.isdir(old_trainer):
        shutil.rmtree(old_trainer, ignore_errors=True)
        say("NOTE: deleted the old %s (checkpoints of an earlier run with the same --name)" % old_trainer)
    if os.path.isfile(old_run):
        try:
            os.remove(old_run)
            say("NOTE: deleted the old %s (written again only when this run finishes)" % old_run)
        except OSError as e:
            say("NOTE: could not delete the old run.json: %s" % e)

    if a.max_seq_length is not None or a.cuda_memory_limit_mib is not None:
        os.environ.setdefault("PYTORCH_CUDA_ALLOC_CONF", "expandable_segments:True")
    if (not a.no_unsloth) and ("gemma4" in a.hf_id.lower() or "gemma-4" in a.hf_id.lower()):
        os.environ.setdefault("UNSLOTH_BLOCK_COMPILE", "0")
        os.environ.setdefault("UNSLOTH_COMPILE_DISABLE", "1")
        os.environ.setdefault("UNSLOTH_GC_KEEP_LAYERS", "0")
        os.environ.setdefault("UNSLOTH_GEMMA4_FLASH_SLIDING", "0")
        os.environ.setdefault("CUDA_LAUNCH_BLOCKING", "1")
    FastLanguageModel = None
    if not a.no_unsloth:
        # unsloth must be imported before transformers/trl.
        try:
            from unsloth import FastLanguageModel
        except Exception as e:
            die("cannot import unsloth (did you run setup.sh and use its venv?): %s" % e)
    import torch
    if not torch.cuda.is_available():
        die("no CUDA GPU visible to torch")
    if a.no_unsloth and ("gemma4" in a.hf_id.lower() or "gemma-4" in a.hf_id.lower()):
        torch.backends.cuda.enable_cudnn_sdp(False)
        say("Disabled cuDNN SDPA for Gemma-4 on SM90 (transformers + peft path)")
    if a.cuda_memory_limit_mib is not None:
        for device in range(torch.cuda.device_count()):
            total = torch.cuda.get_device_properties(device).total_memory
            fraction = min(1.0, a.cuda_memory_limit_mib * 1024**2 / total)
            torch.cuda.set_per_process_memory_fraction(fraction, device)
            say("GPU %d PyTorch allocator limit: %.0f MiB of %.0f MiB" % (device, fraction * total / 1024**2, total / 1024**2))
    if a.max_seq_length is not None or a.cuda_memory_limit_mib is not None:
        say("CUDA allocator configuration after Unsloth import: %s" % (
            os.environ.get("PYTORCH_ALLOC_CONF") or os.environ.get("PYTORCH_CUDA_ALLOC_CONF") or "default"))
    from transformers import AutoTokenizer, EarlyStoppingCallback, TrainerCallback
    from trl import SFTConfig, SFTTrainer
    from datasets import Dataset

    # 1. Measure with the real tokenizer BEFORE loading any weights.
    use_trust = bool(a.trust_remote_code or ("deepseek" in a.hf_id.lower()))
    try:
        tokenizer0 = AutoTokenizer.from_pretrained(a.hf_id, trust_remote_code=use_trust, **tok_kw(a.hf_id))
    except Exception as e:
        die("cannot load the tokenizer for %s (check the id on Hugging Face and the network): %s" % (a.hf_id, e))
    tok0 = getattr(tokenizer0, "tokenizer", tokenizer0)
    if "enable_thinking" not in (getattr(tok0, "chat_template", None) or ""):
        say("NOTE: the chat template does not mention enable_thinking, so thinking cannot be switched off through it.")
    texts = [render(tok0, r["messages"]) for _, r in rows]
    lens = [len(tok0(t, add_special_tokens=False)["input_ids"]) for t in texts]
    stats = {"examples": len(lens), "shortest": min(lens), "median": int(statistics.median(lens)), "longest": max(lens)}
    max_seq = ((max(lens) + 64 + 63) // 64) * 64
    say("tokens per example: shortest %d, median %d, longest %d" % (stats["shortest"], stats["median"], stats["longest"]))
    if a.max_seq_length is not None:
        max_seq = min(max_seq, a.max_seq_length)
        say("%s; max_seq_length = %d" % (length_summary(lens), max_seq))
    else:
        say("max_seq_length = %d (longest + 64, rounded up to a multiple of 64); nothing is truncated" % max_seq)

    # 2. Model + LoRA, exactly as in the notes.
    say("loading %s in %s%s (this downloads the weights the first time)" % (
        a.hf_id, "4-bit (QLoRA)" if a.qlora else "bf16", " [transformers+peft]" if a.no_unsloth else ""))
    try:
        if a.no_unsloth:
            import transformers as _tf
            from peft import LoraConfig, get_peft_model
            _cfg = _tf.AutoConfig.from_pretrained(a.hf_id, trust_remote_code=use_trust)
            _arch = (getattr(_cfg, "architectures", None) or [None])[0]
            _cls = getattr(_tf, _arch, None) if _arch else None
            if _cls is None:
                _cls = _tf.AutoModelForCausalLM
            tokenizer = AutoTokenizer.from_pretrained(a.hf_id, trust_remote_code=use_trust, **tok_kw(a.hf_id))
            _kw = {"dtype": torch.bfloat16, "trust_remote_code": use_trust}
            if a.qlora:
                from transformers import BitsAndBytesConfig
                _kw["quantization_config"] = BitsAndBytesConfig(load_in_4bit=True, bnb_4bit_compute_dtype=torch.bfloat16)
                _kw["device_map"] = "auto"
            model = _cls.from_pretrained(a.hf_id, **_kw)
            if not a.qlora:
                model = model.to("cuda")
        else:
            model, tokenizer = FastLanguageModel.from_pretrained(
                model_name=a.hf_id, max_seq_length=max_seq,
                load_in_4bit=bool(a.qlora), load_in_16bit=not a.qlora, full_finetuning=False,
                trust_remote_code=use_trust)
    except Exception as e:
        die("could not load %s: %s\nIf the id is wrong, find the right one on Hugging Face and pass --model-id." % (a.hf_id, e))
    linears = [(n, n.rsplit(".", 1)[-1]) for n, m in model.named_modules() if "Linear" in type(m).__name__]
    targets, tinfo = discover_lora_targets(linears)
    module_targets = list(targets)  # Linear-module names only (what peft's target_modules can match)
    moe_names = moe_expert_names([(n, p.ndim) for n, p in model.named_parameters()])
    if moe_names:
        for n in moe_names:
            if n not in targets:
                targets.append(n)
        say("MoE model: fused expert weights found (%s); adding them to the LoRA targets" % ", ".join(moe_names))
    say("LoRA targets (%d names): %s" % (len(targets), ", ".join(targets)))
    say("  matched modules per name: %s" % ", ".join("%s x%d" % kv for kv in sorted(tinfo["counts"].items())))
    if tinfo["added"]:
        say("  linear-attention projections added beyond the old list: %s" % ", ".join(tinfo["added"]))
    else:
        say("NOTE: no linear-attention projections found in this model; targets are the old 7 names.")
    if tinfo["base_missing"]:
        say("NOTE: base names not found in the model: %s" % ", ".join(tinfo["base_missing"]))
    if tinfo["skipped_in_vision_tower"]:
        say("  %d candidate modules in a vision/audio tower were counted out" % tinfo["skipped_in_vision_tower"])
    if not targets:
        die("no LoRA target modules found in the loaded model")
    say("LoRA r=%d alpha=%d (alpha: %s), lr %g, seed %d" % (a.rank, a.alpha, a.alpha_source, a.lr, a.seed))
    is_gemma4 = "gemma4" in a.hf_id.lower() or "gemma-4" in a.hf_id.lower()
    if a.no_unsloth:
        model.config.use_cache = False
        model.gradient_checkpointing_enable(gradient_checkpointing_kwargs={"use_reentrant": False})
        model.enable_input_require_grads()
        model = get_peft_model(model, LoraConfig(
            r=a.rank, lora_alpha=a.alpha, target_modules=module_targets,
            lora_dropout=0, bias="none", task_type="CAUSAL_LM",
            **({"exclude_modules": r".*mtp\..*"} if "qwen4" in a.hf_id.lower() else {}),
            **({"target_parameters": ["mlp.experts." + t for t in moe_names]} if moe_names else {})))
    else:
        gc_mode = True if is_gemma4 else "unsloth"
        model = FastLanguageModel.get_peft_model(
            model, r=a.rank, target_modules=targets,
            lora_alpha=a.alpha, lora_dropout=0, bias="none",
            use_gradient_checkpointing=gc_mode, random_state=a.seed, max_seq_length=max_seq)
    tok = getattr(tokenizer, "tokenizer", tokenizer)
    lora_counts = {}
    for n, m in model.named_modules():
        if hasattr(m, "lora_A"):
            leaf = n.rsplit(".", 1)[-1]
            lora_counts[leaf] = lora_counts.get(leaf, 0) + 1
    if moe_names:
        n_expert_lora = sum(1 for n, p in model.named_parameters() if "lora_" in n and ".experts" in n and p.requires_grad)
        say("MoE expert LoRA tensors: %d" % n_expert_lora)
        if n_expert_lora == 0:
            die("this is a MoE model but no LoRA adapter landed on the expert weights (%s): attention-only training "
                "leaves the loss high. Stopping instead of wasting a rental; check the Unsloth/PEFT versions "
                "and the target names above." % ", ".join(moe_names))
    n_train = sum(p.numel() for p in model.parameters() if p.requires_grad)
    n_all = sum(p.numel() for p in model.parameters())
    say("LoRA modules built: %s; trainable parameters %s of %s (%.2f%%)" % (
        ", ".join("%s x%d" % kv for kv in sorted(lora_counts.items())) or "none", format(n_train, ","), format(n_all, ","),
        100.0 * n_train / max(1, n_all)))

    # 3. Dataset: the "text" column, from the loaded tokenizer (checked against the measured lengths).
    texts = [render(tok, r["messages"]) for _, r in rows]
    lens2 = [len(tok(t, add_special_tokens=False)["input_ids"]) for t in texts]
    if max(lens2) > max_seq and a.max_seq_length is None:
        die("an example is %d tokens, longer than max_seq_length %d" % (max(lens2), max_seq))
    train_rows, val_rows = split_rows(rows, a.val_frac, a.val_seed)
    use_val = bool(val_rows)
    val_ids = {id(r) for _, r in val_rows}
    trimmed_train = sum(n > max_seq and id(r) not in val_ids for n, (_, r) in zip(lens2, rows))
    trimmed_val = sum(n > max_seq and id(r) in val_ids for n, (_, r) in zip(lens2, rows))
    if a.max_seq_length is not None:
        say("length cap trims older tokens from %d training and %d validation rows" % (trimmed_train, trimmed_val))
    dataset = Dataset.from_dict({"text": [t for t, (_, r) in zip(texts, rows) if id(r) not in val_ids]})
    val_dataset = Dataset.from_dict({"text": [t for t, (_, r) in zip(texts, rows) if id(r) in val_ids]}) if use_val else None
    if use_val:
        say("split by program id (val-frac %g, val-seed %d): train %d rows / %d programs, validation %d rows / %d programs"
            % (a.val_frac, a.val_seed, len(train_rows), len({group_of(r["id"]) for _, r in train_rows}),
               len(val_rows), len({group_of(r["id"]) for _, r in val_rows})))
    else:
        say("no validation set (--val-frac %g): training on all %d rows, no early stopping" % (a.val_frac, len(rows)))
    val_log_path = os.path.join(a.out, "val_log.tsv")
    if use_val:
        with open(val_log_path, "w", encoding="utf-8", newline="\n") as f:
            f.write("step\ttrain_loss\teval_loss\n")

    class LossLog(TrainerCallback):
        last = None

        def on_log(self, args, state, control, logs=None, **kw):
            if logs and "loss" in logs:
                LossLog.last = logs["loss"]
                say("step %d/%s loss %.4f lr %s" % (state.global_step, state.max_steps, logs["loss"], logs.get("learning_rate")))

    class ValLog(TrainerCallback):
        """Appends step, mean train loss since the last eval, eval_loss to val_log.tsv."""
        pending = []
        best = None

        def on_train_begin(self, args, state, control, **kw):
            if a.resume_from_checkpoint:
                state.best_metric = None
                state.best_model_checkpoint = None
                state.best_global_step = None

        def on_evaluate(self, args, state, control, **kw):
            if a.cuda_memory_limit_mib is not None:
                peak = max(torch.cuda.max_memory_reserved(device) for device in range(torch.cuda.device_count()))
                say("EVAL step %d: peak PyTorch CUDA reservation so far %.0f MiB" % (state.global_step, peak / 1024**2))
            torch.cuda.empty_cache()

        def on_log(self, args, state, control, logs=None, **kw):
            if not logs:
                return
            if "loss" in logs:
                ValLog.pending.append(logs["loss"])
            if "eval_loss" in logs:
                tl = sum(ValLog.pending) / len(ValLog.pending) if ValLog.pending else float("nan")
                ValLog.pending = []
                el = logs["eval_loss"]
                mark = ""
                if ValLog.best is None or el < ValLog.best - a.min_delta:
                    ValLog.best = el
                    mark = " (best so far)"
                with open(val_log_path, "a", encoding="utf-8", newline="\n") as f:
                    f.write("%d\t%.4f\t%.4f\n" % (state.global_step, tl, el))
                say("EVAL step %d: train loss %.4f, eval loss %.4f%s" % (state.global_step, tl, el, mark))

    cfg = dict(
        per_device_train_batch_size=a.batch, gradient_accumulation_steps=a.grad_accum,
        warmup_steps=10, learning_rate=a.lr, logging_steps=1,
        output_dir=os.path.join(a.out, "trainer"), optim=("adamw_torch" if a.no_unsloth else "adamw_8bit"), seed=a.seed,
        dataset_num_proc=1, dataset_text_field="text", report_to="none", save_strategy="no")
    if use_val:
        # Evaluate and checkpoint at the same steps. load_best_model_at_end stays off (a failing
        # reload inside train() would lose the run); the best checkpoint is loaded by hand below.
        cfg.update(per_device_eval_batch_size=1, prediction_loss_only=True, eval_steps=a.eval_steps, save_steps=a.eval_steps,
                   save_strategy="steps", save_total_limit=2, load_best_model_at_end=False,
                   metric_for_best_model="eval_loss", greater_is_better=False)
    if a.max_steps:
        cfg["max_steps"] = a.max_steps
    else:
        cfg["num_train_epochs"] = a.epochs
    def build_cfg(strategy_key, tokenised=False):
        c = dict(cfg)
        if tokenised:
            # Pre-tokenised dataset (input_ids/attention_mask/labels): TRL must not look for a text column.
            c.pop("dataset_text_field", None)
            c["dataset_kwargs"] = {"skip_prepare_dataset": True}
            c["remove_unused_columns"] = False
        if use_val:
            c[strategy_key] = "steps"
        try:
            return SFTConfig(max_seq_length=max_seq, **c)
        except TypeError as e:
            say("NOTE: SFTConfig rejected max_seq_length (%s: %s); trying max_length." % (type(e).__name__, e))
            return SFTConfig(max_length=max_seq, **c)  # newer trl name

    # transformers 4.41+ / 5.x call it eval_strategy; older ones evaluation_strategy.
    try:
        sft = build_cfg("eval_strategy")
        eval_key = "eval_strategy"
    except TypeError as e:
        say("NOTE: eval_strategy was rejected (%s: %s); trying evaluation_strategy." % (type(e).__name__, e))
        sft = build_cfg("evaluation_strategy")
        eval_key = "evaluation_strategy"
    if use_val:
        say("validation every %d steps via %s, eval batch 1, patience %d, min-delta %g, best checkpoint loaded by hand after training"
            % (a.eval_steps, eval_key, a.patience, a.min_delta))

    def make_trainer(kind):
        """kind: "last" (only the final assistant turn is trained), "responses" (every assistant
        turn, via train_on_responses_only) or "full" (all tokens)."""
        cbs = [LossLog()]
        if use_val:
            cbs += [ValLog(), EarlyStoppingCallback(early_stopping_patience=a.patience, early_stopping_threshold=a.min_delta)]
        kw = dict(model=model, train_dataset=dataset, args=sft, callbacks=cbs)
        if use_val:
            kw["eval_dataset"] = val_dataset
        if kind == "last":
            marks = response_markers(tok)
            if not marks:
                say("NOTE: could not derive the turn markers from the chat template.")
                return None, None
            say("last-assistant-turn training; assistant marker %r" % marks[1])
            tr_ex, tr_kept, tr_drop = mask_rows(tok, train_rows, marks[1], max_seq)
            va_ex, va_kept, va_drop = mask_rows(tok, val_rows, marks[1], max_seq)
            drops = tr_drop + va_drop
            if drops:
                for rid, why in drops:
                    say("DROPPED ROW %s: cannot be masked to the final assistant turn (%s)" % (rid, why))
                share = len(drops) / max(1, len(train_rows) + len(val_rows))
                if share > a.max_drop_frac:
                    say("NOTE: %d rows (%.1f%%) cannot be masked, more than --max-drop-frac %g." % (len(drops), 100 * share, a.max_drop_frac))
                    return None, None
                say("WARNING: dropped %d row(s) from training: %s; the rest keep final-assistant-turn masking" % (len(drops), ", ".join(d[0] for d in drops)))
            dropped_rows[:] = [d[0] for d in drops]
            dropped_why[:] = ["%s: %s" % d for d in drops]
            train_rows[:] = tr_kept
            val_rows[:] = va_kept
            if use_val and not val_rows:
                say("NOTE: every validation row was dropped.")
                return None, None
            cols = ("input_ids", "attention_mask", "labels")
            tok_train = Dataset.from_dict({c: [x[c] for x in tr_ex] for c in cols})
            tok_val = Dataset.from_dict({c: [x[c] for x in va_ex] for c in cols}) if use_val else None
            pad_id = tok.pad_token_id if tok.pad_token_id is not None else tok.eos_token_id
            collator = make_collator(pad_id)
            kw["train_dataset"] = tok_train
            if use_val:
                kw["eval_dataset"] = tok_val
            kw["args"] = build_cfg(eval_key, tokenised=True)
            kw["data_collator"] = collator
            try:
                try:
                    tr = SFTTrainer(tokenizer=tokenizer, **kw)
                except TypeError as e:
                    say("NOTE: SFTTrainer rejected tokenizer= (%s: %s); trying processing_class=." % (type(e).__name__, e))
                    tr = SFTTrainer(processing_class=tokenizer, **kw)
                if tr.data_collator is not collator:
                    say("NOTE: the trainer replaced the data collator; putting the masking collator back.")
                    tr.data_collator = collator
                # What the model will actually see: collate the first rows and look at the labels.
                for name, ds in (("train", tr.train_dataset), ("validation", tr.eval_dataset if use_val else None)):
                    if ds is None:
                        continue
                    if "labels" not in ds.column_names:
                        raise RuntimeError("the %s dataset lost its labels column" % name)
                    batch = collator([ds[i] for i in range(min(2, len(ds)))])
                    ids, lab = batch["input_ids"][0].tolist(), batch["labels"][0].tolist()
                    kept = sum(1 for x in lab if x != -100)
                    if kept == 0 or kept == len(ids):
                        msg = "the %s set is NOT response-masked (%d of %d tokens score)" % (name, kept, len(ids))
                        if name == "validation":
                            die(msg + ": its eval loss would cover the prompts, and early stopping and best-checkpoint choice would follow that. "
                                "Fix the masking, or run with --val-frac 0 to train without validation.")
                        raise RuntimeError(msg)
                    say("masking check (%s): first example trains on %d of %d tokens" % (name, kept, len(ids)))
                multi = sum(1 for _, r in train_rows if sum(1 for m in r["messages"] if m["role"] == "assistant") > 1)
                say("%d of %d training rows are multi-turn: their prompts and first (wrong) answers are masked" % (multi, len(train_rows)))
                return tr, "final assistant turn only"
            except SystemExit:
                raise
            except Exception as e:
                say("NOTE: the last-assistant-turn setup failed (%s: %s)." % (type(e).__name__, e))
                return None, None
        try:
            tr = SFTTrainer(tokenizer=tokenizer, **kw)
        except TypeError as e:
            say("NOTE: SFTTrainer rejected tokenizer= (%s: %s); trying processing_class=." % (type(e).__name__, e))
            tr = SFTTrainer(processing_class=tokenizer, **kw)  # newer trl name
        if kind == "full":
            return tr, "full text (all tokens)"
        try:
            from unsloth.chat_templates import train_on_responses_only
        except Exception as e:
            say("NOTE: train_on_responses_only is not importable (%s): training on the full text." % e)
            return None, None
        marks = response_markers(tok)
        if not marks:
            say("NOTE: could not derive the turn markers from the chat template: training on the full text.")
            return None, None
        say("assistant-only training; user marker %r, assistant marker %r" % marks)
        try:
            tr = train_on_responses_only(tr, instruction_part=marks[0], response_part=marks[1])
            ids = tr.train_dataset[0]["labels"]
            kept = sum(1 for x in ids if x != -100)
            if kept == 0 or kept == len(ids):
                say("NOTE: the response masking kept %d of %d tokens (wrong): training on the full text." % (kept, len(ids)))
                return None, None
            say("response masking check: first example trains on %d of %d tokens" % (kept, len(ids)))
            if use_val:
                vids = tr.eval_dataset[0]["labels"]
                vkept = sum(1 for x in vids if x != -100)
                if vkept == 0 or vkept == len(vids):
                    die("the validation set is NOT response-masked (%d of %d tokens score): its eval loss would cover the prompts, "
                        "and early stopping and best-checkpoint choice would follow that. Fix the masking, or run with --val-frac 0 "
                        "to train without validation." % (vkept, len(vids)))
                else:
                    say("validation masking check: first validation example scores %d of %d tokens" % (vkept, len(vids)))
            return tr, "ALL assistant turns (fallback: the wrong first answer of fix rows is trained too)"
        except Exception as e:
            say("NOTE: train_on_responses_only failed (%s): training on the full text." % e)
            return None, None

    dropped_rows, dropped_why = [], []
    trainer, mode = make_trainer("last")
    if trainer is None and not a.allow_mask_fallback:
        die("final-assistant-turn masking could not be set up (see the NOTE lines above) and --allow-mask-fallback is not set: "
            "stopping instead of training on the wrong answers of the fix rows. Fix the cause, or pass --allow-mask-fallback.")
    if trainer is None:
        if trimmed_train or trimmed_val:
            die("the length cap requires the final-assistant-turn tokenization path for over-length rows")
        say("WARNING: --allow-mask-fallback: falling back from last-assistant-turn masking; see the NOTE lines above.")
        dropped_rows[:] = []
        dropped_why[:] = []
        trainer, mode = make_trainer("responses")
    if trainer is None:
        trainer, mode = make_trainer("full")

    say("training (%s), batch %d x grad-accum %d, lr %g, %s" % (
        mode, a.batch, a.grad_accum, a.lr, ("max_steps %d" % a.max_steps) if a.max_steps else ("%g epochs" % a.epochs)))
    t_train = time.time()
    lora_dir = os.path.join(a.out, "lora")
    try:
        result = trainer.train(resume_from_checkpoint=a.resume_from_checkpoint)
    except BaseException as e:
        say("ERROR: training stopped with %s: %s" % (type(e).__name__, e))
        try:
            model.save_pretrained(lora_dir)
            tokenizer.save_pretrained(lora_dir)
            say("NOTE: saved the in-memory adapter (the weights as they were when training stopped, NOT the best checkpoint) to %s. "
                "Checkpoints, if any, are in %s." % (lora_dir, os.path.join(a.out, "trainer")))
        except Exception as e2:
            say("ERROR: could not save the in-memory adapter either: %s" % e2)
        raise
    steps = trainer.state.global_step
    say("training finished: %d steps, final logged loss %s, %.1f min" % (steps, LossLog.last, (time.time() - t_train) / 60))
    best_eval = getattr(trainer.state, "best_metric", None) if use_val else None
    best_ckpt = getattr(trainer.state, "best_model_checkpoint", None) if use_val else None
    if use_val:
        say("best eval loss %s at %s%s" % (
            best_eval, best_ckpt,
            " (stopped early at step %d of %d)" % (steps, trainer.state.max_steps) if steps < trainer.state.max_steps else ""))

    # Load the best checkpoint's adapter weights by hand; any failure falls back to the last weights.
    exported = "last weights (step %d)" % steps
    if use_val and best_ckpt:
        try:
            from peft import set_peft_model_state_dict
            from safetensors.torch import load_file
            wfile = os.path.join(best_ckpt, "adapter_model.safetensors")
            if not os.path.isfile(wfile):
                raise FileNotFoundError("no adapter_model.safetensors in %s (rotated away or never written)" % best_ckpt)
            res = set_peft_model_state_dict(model, load_file(wfile))
            unexpected = list(getattr(res, "unexpected_keys", None) or [])
            if unexpected:
                raise RuntimeError("%d adapter keys did not match the model, e.g. %s" % (len(unexpected), unexpected[0]))
            exported = "best checkpoint %s (eval loss %s)" % (best_ckpt, best_eval)
        except Exception as e:
            say("NOTE: could not load the best checkpoint (%s: %s); keeping the LAST weights, not the best." % (type(e).__name__, e))
    elif use_val:
        say("NOTE: no best checkpoint was recorded; keeping the last weights.")
    say("weights exported: %s" % exported)

    # 4. Save the adapter.
    model.save_pretrained(lora_dir)
    tokenizer.save_pretrained(lora_dir)
    say("LoRA adapter saved to %s (%s)" % (lora_dir, exported))

    # 5. One sample reply, so the person can see Hooah come out.
    try:
        if a.no_unsloth:
            model.eval()
        else:
            FastLanguageModel.for_inference(model)
        first = next(m for m in rows[0][1]["messages"] if m["role"] == "user")
        msgs = [m for m in rows[0][1]["messages"][:rows[0][1]["messages"].index(first) + 1]]
        prompt = render(tok, msgs, generation=True)
        enc = tok(prompt, return_tensors="pt", add_special_tokens=False).to("cuda")
        with torch.no_grad(), torch.amp.autocast("cuda", dtype=torch.bfloat16):
            gen = model.generate(**enc, max_new_tokens=400, do_sample=False)
        reply = tok.decode(gen[0][enc["input_ids"].shape[1]:], skip_special_tokens=True)
        with open(os.path.join(a.out, "sample.txt"), "w", encoding="utf-8") as f:
            f.write("example id: %s\n--- reply (max 400 new tokens) ---\n%s\n" % (rows[0][1]["id"], reply))
        say("sample reply saved to sample.txt")
    except Exception as e:
        say("NOTE: could not make the sample reply: %s" % e)

    # 5b. Merged 16-bit weights for vLLM (out/NAME/merged16).
    merged_dir = os.path.join(a.out, "merged16")
    merged_ok = None
    if not a.no_merge or (a.no_unsloth and a.gguf_list):
        say("saving merged 16-bit weights to %s (for vLLM)" % merged_dir)
        try:
            if os.path.isdir(merged_dir):
                shutil.rmtree(merged_dir, ignore_errors=True)
            if a.no_unsloth:
                merged_model = model.merge_and_unload()
                merged_model.save_pretrained(merged_dir, safe_serialization=True)
                tokenizer.save_pretrained(merged_dir)
            else:
                model.save_pretrained_merged(merged_dir, tokenizer, save_method="merged_16bit")
            merged_ok = bool(glob.glob(os.path.join(merged_dir, "*.safetensors")))
            say("merged 16-bit weights %s" % ("saved" if merged_ok else "NOT FOUND after saving (no .safetensors)"))
        except Exception as e:
            merged_ok = False
            say("ERROR: merged 16-bit export failed: %s" % e)

    # 6. GGUF export and the Ollama Modelfile.
    gguf_dir = os.path.join(a.out, "gguf")
    gguf_done, gguf_failed = [], []
    if a.no_unsloth and a.gguf_list:
        import subprocess
        os.makedirs(gguf_dir, exist_ok=True)
        llama_dir = os.path.expanduser("~/.unsloth/llama.cpp")
        conv = os.path.join(llama_dir, "convert_hf_to_gguf.py")
        quant_bin = os.path.join(llama_dir, "llama-quantize")
        bf16_gguf = os.path.join(gguf_dir, f"{a.name}.bf16.gguf")
        try:
            say("converting merged16 to bf16 GGUF via llama.cpp ...")
            subprocess.run([sys.executable, conv, merged_dir, "--outfile", bf16_gguf, "--outtype", "bf16"], check=True)
            for q in a.gguf_list:
                q_up = q.upper()
                if q_up in ("BF16", "F16", "F32"):
                    if q_up == "BF16":
                        gguf_done.append(q)
                    else:
                        out_q = os.path.join(gguf_dir, f"{a.name}.{q_up}.gguf")
                        subprocess.run([sys.executable, conv, merged_dir, "--outfile", out_q, "--outtype", q.lower()], check=True)
                        gguf_done.append(q)
                else:
                    out_q = os.path.join(gguf_dir, f"{a.name}.{q_up}.gguf")
                    say("quantizing GGUF %s ..." % q_up)
                    subprocess.run([quant_bin, bf16_gguf, out_q, q_up], check=True)
                    gguf_done.append(q)
            if "bf16" not in [x.lower() for x in a.gguf_list] and os.path.isfile(bf16_gguf) and not a.keep_intermediate:
                os.remove(bf16_gguf)
        except Exception as e:
            gguf_failed.extend([q for q in a.gguf_list if q not in gguf_done])
            say("ERROR: GGUF export failed: %s" % e)
    else:
        for q in a.gguf_list:
            say("exporting GGUF %s (slow; it merges the weights first)" % q)
            try:
                model.save_pretrained_gguf(gguf_dir, tokenizer, quantization_method=q)
                gguf_done.append(q)
            except Exception as e:
                gguf_failed.append(q)
                say("ERROR: GGUF export %s failed: %s" % (q, e))
    if a.gguf_list:
        os.makedirs(gguf_dir, exist_ok=True)
        # Unsloth may write next to the folder (e.g. gguf_gguf): gather every .gguf into gguf/.
        for f in find_ggufs(a.out):
            if os.path.dirname(os.path.abspath(f)) != os.path.abspath(gguf_dir):
                shutil.move(f, os.path.join(gguf_dir, os.path.basename(f)))
        found = find_ggufs(gguf_dir)
        want = [q.lower() for q in a.gguf_list]
        if found and not a.keep_intermediate:
            for m in cleanup_export(gguf_dir, gguf_dir + "_gguf", want):
                say(m)
        import re as _re
        renamed = []
        for f in find_ggufs(gguf_dir):
            base = os.path.basename(f)
            if base.lower().startswith(a.name.lower() + "."):
                renamed.append(f)
                continue
            m = _re.search(r"([._-](?:Q[0-9]_[A-Za-z0-9_]+|BF16|F16|F32)\.gguf)$", base, _re.I)
            new_base = f"{a.name}.{m.group(1)[1:]}" if m else f"{a.name}.{base}"
            dst = os.path.join(os.path.dirname(f), new_base)
            if dst != f and not os.path.exists(dst):
                os.replace(f, dst)
                renamed.append(dst)
            else:
                renamed.append(f)
        found = sorted(renamed)
        q4 = [f for f in found if "q4_k_m" in os.path.basename(f).lower()]
        main_file = q4[0] if q4 else (found[0] if found else None)
        if main_file:
            with open(os.path.join(a.out, "Modelfile"), "w", encoding="utf-8") as f:
                f.write(modelfile_text(a.name, os.path.basename(main_file), a.hf_id))
            say("Modelfile written (FROM ./gguf/%s)" % os.path.basename(main_file))
        else:
            say("ERROR: no .gguf file was produced; no Modelfile written")

    # 7. run.json (written last: its presence means the run finished).
    info = {
        "name": a.name, "model_id": a.hf_id, "data": os.path.abspath(a.data), "example_shapes": shapes,
        "settings": {"epochs": a.epochs, "max_steps": a.max_steps, "lr": a.lr, "rank": a.rank, "alpha": a.alpha, "alpha_source": a.alpha_source,
                     "lora_targets": targets, "lora_modules": lora_counts, "trainable_params": n_train,
                     "batch": a.batch, "grad_accum": a.grad_accum, "seed": a.seed, "qlora": bool(a.qlora), "warmup_steps": 10,
                     "val_frac": a.val_frac, "val_seed": a.val_seed, "eval_steps": a.eval_steps,
                     "patience": a.patience, "min_delta": a.min_delta,
                     "optim": "adamw_8bit", "bf16_lora": True, "gguf": a.gguf_list},
        "training_on": mode, "dropped_rows": list(dropped_rows), "dropped_rows_why": list(dropped_why),
        "allow_mask_fallback": a.allow_mask_fallback, "token_stats": stats, "max_seq_length": max_seq,
        "trimmed_train_rows": trimmed_train, "trimmed_val_rows": trimmed_val,
        "cuda_memory_limit_mib": a.cuda_memory_limit_mib, "resumed_from_checkpoint": a.resume_from_checkpoint,
        "train_rows": len(train_rows), "val_rows": len(val_rows), "best_eval_loss": best_eval,
        "best_checkpoint": best_ckpt, "weights_exported": exported,
        "steps": steps, "final_loss": LossLog.last, "train_loss_mean": result.metrics.get("train_loss"),
        "merged16": merged_dir if merged_ok else None, "merged_ok": merged_ok,
        "gguf_done": gguf_done, "gguf_failed": gguf_failed, "gguf_files": [os.path.basename(f) for f in find_ggufs(gguf_dir)],
        "wall_seconds": round(time.time() - t_start, 1), "versions": versions(),
    }
    with open(os.path.join(a.out, "run.json"), "w", encoding="utf-8") as f:
        json.dump(info, f, indent=2)
    say("run.json written; total %.1f min" % (info["wall_seconds"] / 60))
    export_ok = not gguf_failed and (not a.gguf_list or bool(gguf_done))
    if export_ok and not a.keep_intermediate:
        tdir = os.path.join(a.out, "trainer")
        if os.path.isdir(tdir):
            shutil.rmtree(tdir, ignore_errors=True)
            say("deleted trainer checkpoints %s (--keep-intermediate keeps them)" % tdir)
    if merged_ok is False:
        die("the merged 16-bit export failed (the LoRA adapter in %s is fine; vLLM needs %s)" % (lora_dir, merged_dir))
    if gguf_failed:
        die("GGUF export failed for: %s (the LoRA adapter in %s is fine)" % (", ".join(gguf_failed), lora_dir))


if __name__ == "__main__":
    main()
