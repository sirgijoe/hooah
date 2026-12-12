"""No-GPU check of a model's tokenizer + chat template against train.py's response masking.

Usage (from training\\scripts):  python preflight_tokenizer.py [--model-id Qwen/Qwen4-35B-A3B] [--data ..\\data\\hooah_train_5.jsonl] [--n 200]
Needs: pip install transformers>=5.26 tiktoken huggingface_hub   (downloads tokenizer files only, no weights)
Prints PASS or FAIL lines and the rendered template for one example.
"""
import argparse, importlib.util, os, random, sys

p = argparse.ArgumentParser()
p.add_argument("--model-id", default="Qwen/Qwen4-35B-A3B")
p.add_argument("--data", default=os.path.join("..", "data", "hooah_train_5.jsonl"))
p.add_argument("--n", type=int, default=200)
a = p.parse_args()

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("train_mod", os.path.join(here, "train.py"))
T = importlib.util.module_from_spec(spec); spec.loader.exec_module(T)

from transformers import AutoTokenizer
tok = AutoTokenizer.from_pretrained(a.model_id, **T.tok_kw(a.model_id))
tok = getattr(tok, "tokenizer", tok)
fails = []

def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name + (" - " + detail if detail else ""))
    if not ok: fails.append(name)

check("fast tokenizer gives offsets", getattr(tok, "is_fast", False))
tmpl = getattr(tok, "chat_template", None) or ""
check("template mentions enable_thinking", "enable_thinking" in tmpl)
markers = T.response_markers(tok)
check("response markers found", markers is not None, repr(markers))
if markers is None:
    sys.exit(1)
rows = T.load_rows(a.data)
rows = list(enumerate(rows, 1)) if rows and not isinstance(rows[0], tuple) else rows
random.seed(1); sample = random.sample(rows, min(a.n, len(rows)))
ex, kept, dropped = T.mask_rows(tok, sample, markers[1])
check("rows masked without errors", not dropped, "%d of %d dropped: %s" % (len(dropped), len(sample), dropped[:3]))

bad = 0
for e in ex:
    text = tok.decode([t for t in e["input_ids"]])
    trained = tok.decode([t for t, l in zip(e["input_ids"], e["labels"]) if l != -100])
    if "<|im_start|>user" in trained or "<|im_start|>system" in trained or not trained.strip():
        bad += 1
check("trained span is only the final answer", bad == 0, "%d bad" % bad)
if ex:
    r = kept[0][1]["messages"]
    print("\n--- rendered example (thinking off) ---\n" + T.render(tok, r)[-900:])
    print("\n--- trained text of that example ---\n" + tok.decode([t for t, l in zip(ex[0]["input_ids"], ex[0]["labels"]) if l != -100])[-400:])
print("\nRESULT:", "FAIL " + ", ".join(fails) if fails else "PASS")
sys.exit(1 if fails else 0)
