#!/usr/bin/env python3
"""GRPO for Hooah with TRL's GRPOTrainer: binary execution reward from the hua judge.

  python grpo.py --model 4b --adapter ~/hooah-train/out/hooah-4b-nofm/lora \\
                 --data ~/hooah-train/data/hooah-pilot-nofm.jsonl --name grpo-4b-r1
  python grpo.py --merged-model DIR --data FILE --name NAME          (start from a merged model instead)
  python grpo.py --self-test                                         (no GPU, no network; uses the real hua binary)

Start point: a LoRA adapter made by train.py (it is merged into the bf16 base, saved as
OUT/sft_merged, and a NEW LoRA is trained on top, which is what TRL's vLLM weight sync handles
best) or an already merged model. Prompts: system + user messages of the fn-style, single-turn rows
of an assemble.py file, Qwen3.5 chat template with thinking off (chat_template_kwargs
enable_thinking=False, as train.py renders). Reward per completion, binary, no partial credit:
1.0 if the reply has a fenced code block and passes `hua check` and the shown + hidden tests
(+ independent ok tests from corpus/indep/*.tsv) through the eval-like judge of
corpus/tools/harvest.py, else 0.0 (no code, junk, check error, failed test, 10 s limit). The reply's
own >> lines are ignored, as in the eval. Results are cached by code hash.

Outputs in ~/hooah-train/out/NAME: lora/ (the new adapter; only meaningful on top of sft_merged),
merged/ (everything merged, 16-bit), gguf/ + Modelfile, reward_log.tsv (step, mean reward, std,
fraction of zero-variance groups), samples.jsonl (replies with their reward, to read for reward
hacking), trainer/checkpoint-N (adapters, every --save-steps), run.json.
Pick the checkpoint by held-out pass rate, not by reward: `--export-checkpoint trainer/checkpoint-N`.

Needs on the instance: torch, transformers, trl, peft, datasets, and vllm for generation (use
--no-vllm for slow HF generation); unsloth only for the GGUF export step. The hua binary of the repo
checkout (--repo, default ~/hua; `cargo build --release`) judges the replies.
"""
import argparse
import concurrent.futures as cf
import dataclasses
import json
import os
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import hua_judge as hj  # noqa: E402

MODEL_IDS = {"4b": "unsloth/Qwen3.5-4B", "9b": "unsloth/Qwen3.5-9B", "27b": "unsloth/Qwen3.5-27B"}
HOME = os.path.expanduser("~/hooah-train")
TARGETS = "q_proj,k_proj,v_proj,o_proj,gate_proj,up_proj,down_proj"


def die(msg):
    hj.die(msg)


# ---------------------------------------------------------------- reward (no GPU needed)

def completion_text(c):
    """TRL passes a string (standard prompts) or a list of message dicts (conversational)."""
    if isinstance(c, str):
        return c
    if isinstance(c, (list, tuple)) and c:
        m = c[0]
        if isinstance(m, dict):
            return str(m.get("content") or "")
        return str(m)
    if isinstance(c, dict):
        return str(c.get("content") or "")
    return ""


class RewardFn:
    """Callable for GRPOTrainer(reward_funcs=...). Judges the completions of a batch in parallel
    with a per-completion time limit; binary reward; cache by code hash (inside Judge)."""

    __name__ = "hua_reward"

    def __init__(self, judge, workers=16, sample_path=None, sample_every=20, require_fence=True):
        self.judge = judge
        self.pool = cf.ThreadPoolExecutor(max_workers=workers)
        self.sample_path = sample_path
        self.sample_every = sample_every
        self.require_fence = require_fence
        self.last_sample_step = -10 ** 9
        self.lock = threading.Lock()
        self.timeouts = 0

    def __call__(self, prompts=None, completions=None, **kw):
        ids, fns, shown, hidden = kw["id"], kw["fn"], kw["shown"], kw["hidden"]
        futs = []
        for i, c in enumerate(completions):
            futs.append(self.pool.submit(self.judge.evaluate, ids[i], fns[i], list(shown[i]), list(hidden[i]),
                                         completion_text(c), False, self.require_fence))
        results = []
        for f in futs:
            try:
                results.append(f.result())
            except Exception as e:  # never let a judge problem kill the run: reward 0
                results.append({"passed": False, "kind": "judge_error", "message": str(e), "code": ""})
        rewards = [1.0 if r["passed"] else 0.0 for r in results]
        self.timeouts += sum(1 for r in results if r["kind"] == "timeout")
        lm = kw.get("log_metric")
        if callable(lm):
            try:
                lm("hua/pass_rate", sum(rewards) / max(1, len(rewards)))
                lm("hua/cache_hit_rate", self.judge.hits / max(1, self.judge.hits + self.judge.misses))
                lm("hua/timeouts_total", float(self.timeouts))
            except Exception:
                pass
        self._sample(kw.get("trainer_state"), ids, completions, results, rewards)
        return rewards

    def _sample(self, state, ids, completions, results, rewards):
        if not self.sample_path:
            return
        step = getattr(state, "global_step", 0) if state is not None else 0
        with self.lock:
            if step - self.last_sample_step < self.sample_every:
                return
            self.last_sample_step = step
        recs = []
        for want in (1.0, 0.0):
            for i, r in enumerate(rewards):
                if r == want:
                    recs.append({"step": step, "id": ids[i], "reward": r, "kind": results[i]["kind"],
                                 "reply": completion_text(completions[i])[:6000]})
                    break
        with self.lock, open(self.sample_path, "a", encoding="utf-8") as f:
            for r in recs:
                f.write(json.dumps(r, ensure_ascii=False) + "\n")


def build_prompt_rows(tasks, indep):
    """Dataset rows: conversational prompt (system+user), plus the columns the reward needs.
    hidden already includes the independent ok tests."""
    return [{"prompt": [{"role": "system", "content": t["system"]}, {"role": "user", "content": t["user"]}],
             "id": t["id"], "fn": t["fn"], "shown": t["shown"], "hidden": hj.with_indep(t, indep)} for t in tasks]


def band_filter(tasks, state_path):
    """Keep tasks the sampler solved sometimes but not always (rft.py OUT.tasks.jsonl): only those give
    GRPO a learning signal (a group with all-equal rewards has zero advantage)."""
    st = {}
    with open(state_path, encoding="utf-8", errors="replace") as f:
        for line in f:
            try:
                r = json.loads(line)
                st[r["id"]] = r
            except (ValueError, KeyError, TypeError):
                pass
    keep = [t for t in tasks if t["id"] in st and 0 < st[t["id"]]["n_pass"] < st[t["id"]]["n_samples"]]
    return keep, {"in_state": sum(1 for t in tasks if t["id"] in st),
                  "never_passed": sum(1 for t in tasks if t["id"] in st and st[t["id"]]["n_pass"] == 0),
                  "always_passed": sum(1 for t in tasks if t["id"] in st and st[t["id"]]["n_pass"] == st[t["id"]]["n_samples"])}


# ---------------------------------------------------------------- self-test

def self_test(a):
    repo = os.path.expanduser(a.repo)
    data = os.path.join(repo, "corpus", "out", "hooah-pilot-nofm.jsonl")
    problems = []
    if not os.path.isfile(data):
        print("SELF-TEST FAILED: %s not found (give --repo)" % data)
        return 1
    tasks, _ = hj.load_tasks(data)
    byid = {t["id"]: t for t in tasks}
    if "data-567" not in byid:
        print("SELF-TEST FAILED: corpus row data-567 missing")
        return 1
    t = byid["data-567"]
    good = None
    with open(data, encoding="utf-8") as f:
        for line in f:
            r = json.loads(line)
            if r["id"] == "data-567":
                good = r["messages"][2]["content"]
    bad = "```hua\nfn damage_after_armor(raw Int, defense Int) Int\n    raw - defense\n```"
    hidden_only = "```hua\nfn damage_after_armor(raw Int, defense Int) Int\n    (raw - defense).max(1).min(7)\n```"
    junk = "Sorry, I cannot help with that."
    unfenced = "fn damage_after_armor(raw Int, defense Int) Int\n    (raw - defense).max(1)\n"
    loop = "```hua\nfn damage_after_armor(raw Int, defense Int) Int\n    while true\n        raw = raw\n    raw\n```"
    judge = hj.Judge(repo, hua=a.hua, time_limit=10.0, build=True)
    try:
        rf = RewardFn(judge, workers=4)
        cases = [("pass", good, 1.0), ("fail shown", bad, 0.0), ("fail hidden", hidden_only, 0.0), ("junk", junk, 0.0),
                 ("empty", "", 0.0), ("no fence", unfenced, 0.0), ("infinite loop (10 s limit)", loop, 0.0)]
        # conversational shape for some, plain strings for others
        comps = [[{"role": "assistant", "content": c}] if i % 2 == 0 else c for i, (_, c, _) in enumerate(cases)]
        n = len(cases)
        t0 = time.time()
        got = rf(prompts=[None] * n, completions=comps, id=[t["id"]] * n, fn=[t["fn"]] * n,
                 shown=[t["shown"]] * n, hidden=[t["hidden"]] * n)
        el = time.time() - t0
        for (name, _, want), g in zip(cases, got):
            print("  %-26s reward %s" % (name, g))
            if g != want:
                problems.append("%s: reward %s, wanted %s" % (name, g, want))
        if el > 14:
            problems.append("batch took %.1f s: the 10 s limit or the parallelism is not working" % el)
        print("  batch of %d judged in %.1f s" % (n, el))
        h0 = judge.hits
        again = rf(prompts=[None], completions=[good], id=[t["id"]], fn=[t["fn"]], shown=[t["shown"]], hidden=[t["hidden"]])
        if again != [1.0] or judge.hits <= h0:
            problems.append("cache did not serve the repeated completion")
        # independent tests are part of the reward: a false ok test makes the good reply fail
        hid2 = hj.with_indep(t, {t["id"]: ["damage_after_armor(100, 1) == 5"]})
        if rf(prompts=[None], completions=["```hua\nfn damage_after_armor(raw Int, defense Int) Int\n    (raw - defense).max(1)\n```"],
              id=[t["id"]], fn=[t["fn"]], shown=[t["shown"]], hidden=[hid2]) != [0.0]:
            problems.append("independent test line was not applied")
    finally:
        judge.close()
    # dataset rows and band filter
    rows = build_prompt_rows([t], {t["id"]: ["damage_after_armor(100, 1) == 99"]})
    if rows[0]["prompt"][0]["role"] != "system" or rows[0]["prompt"][1]["role"] != "user" or len(rows[0]["prompt"]) != 2:
        problems.append("prompt rows are not [system, user]")
    if "damage_after_armor(100, 1) == 99" not in rows[0]["hidden"]:
        problems.append("independent test missing from hidden column")
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        p = os.path.join(tmp, "s.jsonl")
        with open(p, "w") as f:
            for i, (n_pass, n) in enumerate(((0, 8), (3, 8), (8, 8))):
                f.write(json.dumps({"id": "t%d" % i, "n_pass": n_pass, "n_samples": n}) + "\n")
        fake = [{"id": "t%d" % i} for i in range(4)]
        keep, info = band_filter(fake, p)
        if [k["id"] for k in keep] != ["t1"] or info["never_passed"] != 1 or info["always_passed"] != 1:
            problems.append("band_filter gave %s %s" % ([k["id"] for k in keep], info))
    for bad_args in (["--batch", "6", "--grad-accum", "1", "--group-size", "8"],):
        import contextlib
        import io
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                parse_args(["--model", "4b", "--data", data, "--name", "x", "--adapter", "/tmp/none"] + bad_args)
            problems.append("batch not divisible by group size was accepted")
        except SystemExit:
            pass
    print("SELF-TEST " + ("FAILED: " + "; ".join(problems) if problems else "OK"))
    return 1 if problems else 0


# ---------------------------------------------------------------- arguments

def parse_args(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--model", choices=sorted(MODEL_IDS), help="base model size (needed with --adapter unless adapter_config.json names it)")
    p.add_argument("--model-id", help="Hugging Face id of the base; overrides --model")
    p.add_argument("--adapter", help="LoRA adapter folder made by train.py (OUT/NAME/lora)")
    p.add_argument("--merged-model", help="folder of an already merged model (instead of base + --adapter)")
    p.add_argument("--data", help="assemble.py JSONL (fn-style, single-turn rows are the prompts)")
    p.add_argument("--name", help="output folder name: ~/hooah-train/out/NAME")
    p.add_argument("--repo", default=hj.default_repo(), help="repo checkout with corpus/ and target/release/hua (default ~/hua)")
    p.add_argument("--hua", help="hua binary (default REPO/target/release/hua)")
    p.add_argument("--indep-dir", help="independent test TSVs (default REPO/corpus/indep; missing = none)")
    p.add_argument("--no-indep", action="store_true")
    p.add_argument("--rft-state", help="rft.py OUT.tasks.jsonl: train only on tasks solved some but not all of the k times")
    p.add_argument("--limit", type=int, help="use at most N prompts (smoke test)")
    p.add_argument("--max-prompt-tokens", type=int, default=1536, help="drop prompts longer than this (default %(default)s)")
    # GRPO
    p.add_argument("--group-size", type=int, default=8, help="completions per prompt (default %(default)s)")
    p.add_argument("--batch", type=int, default=8, help="completions per device per forward batch; with --grad-accum must be a multiple of --group-size (default %(default)s)")
    p.add_argument("--grad-accum", type=int, default=4, help="default 4: 8 x 4 = 32 completions = 4 prompts per step")
    p.add_argument("--lr", type=float, default=5e-6, help="learning rate; conservative range 1e-6 to 5e-6 (default %(default)s)")
    p.add_argument("--beta", type=float, default=0.005, help="KL coefficient, small (0 = no reference model; default %(default)s)")
    p.add_argument("--max-completion", type=int, default=2048, help="max completion tokens (default %(default)s)")
    p.add_argument("--temperature", type=float, default=1.0)
    p.add_argument("--top-p", type=float, default=1.0)
    p.add_argument("--epochs", type=float, default=1.0)
    p.add_argument("--max-steps", type=int, default=-1, help="optimizer steps; overrides --epochs (smoke run)")
    p.add_argument("--loss-type", help="TRL loss_type (default: TRL's own default)")
    p.add_argument("--mask-truncated", action="store_true", help="leave completions cut off at --max-completion out of the loss")
    p.add_argument("--save-steps", type=int, default=50)
    p.add_argument("--seed", type=int, default=3407)
    p.add_argument("--rank", type=int, default=16, help="rank of the new LoRA (default %(default)s)")
    p.add_argument("--alpha", type=int, default=16)
    p.add_argument("--target-modules", default=TARGETS)
    # generation
    p.add_argument("--no-vllm", action="store_true", help="generate with transformers (very slow)")
    p.add_argument("--vllm-mode", choices=("colocate", "server"), default="colocate")
    p.add_argument("--vllm-gpu-mem", type=float, default=0.3, help="colocate: share of GPU memory for vLLM (default %(default)s)")
    # judge
    p.add_argument("--judge-workers", type=int, default=max(2, min(32, os.cpu_count() or 4)))
    p.add_argument("--judge-time-limit", type=float, default=10.0, help="seconds per completion (default %(default)s)")
    p.add_argument("--sample-every", type=int, default=20, help="write one passing and one failing reply to samples.jsonl every N steps")
    # export
    p.add_argument("--gguf", default="q4_k_m,q8_0", help="comma list; empty to skip")
    p.add_argument("--keep-intermediate", action="store_true", help="keep sft_merged and trainer checkpoints")
    p.add_argument("--export-checkpoint", help="skip training: merge this trainer/checkpoint-N onto OUT/sft_merged into OUT/merged and export it")
    p.add_argument("--gguf-only", action="store_true", help=argparse.SUPPRESS)  # internal: the Unsloth export step
    p.add_argument("--self-test", action="store_true", help="check the reward function on canned completions (no GPU, no network)")
    a = p.parse_args(argv)
    if a.self_test:
        return a
    if not a.name:
        p.error("--name is required")
    if a.gguf_only or a.export_checkpoint:
        a.out = os.path.join(HOME, "out", a.name)
        a.gguf_list = [q.strip() for q in a.gguf.split(",") if q.strip()]
        return a
    if not a.data:
        p.error("--data is required")
    if not os.path.isfile(os.path.expanduser(a.data)):
        p.error("data file not found: %s" % a.data)
    if not (a.adapter or a.merged_model):
        p.error("give --adapter (made by train.py) or --merged-model")
    if a.adapter and a.merged_model:
        p.error("give either --adapter or --merged-model, not both")
    if a.group_size < 2:
        p.error("--group-size must be at least 2")
    if (a.batch * a.grad_accum) % a.group_size:
        p.error("--batch x --grad-accum (%d) must be a multiple of --group-size (%d)" % (a.batch * a.grad_accum, a.group_size))
    if not 0 <= a.beta < 1:
        p.error("--beta must be at least 0 and below 1")
    if a.lr > 1e-4:
        p.error("--lr %g is far above the conservative GRPO range (1e-6 to 5e-6)" % a.lr)
    a.data = os.path.expanduser(a.data)
    a.out = os.path.join(HOME, "out", a.name)
    a.gguf_list = [q.strip() for q in a.gguf.split(",") if q.strip()]
    return a


# ---------------------------------------------------------------- GPU side (lazy imports)

def versions():
    import importlib.metadata as md
    out = {"python": sys.version.split()[0]}
    for pkg in ("torch", "transformers", "trl", "peft", "vllm", "datasets", "unsloth"):
        try:
            out[pkg] = md.version(pkg)
        except Exception:
            out[pkg] = None
    return out


def make_config(cls, required, **kw):
    """Build a TRL/transformers config, dropping keys this version does not have (told to the user).
    A dropped key in `required` is an error."""
    names = {f.name for f in dataclasses.fields(cls)}
    dropped = [k for k in kw if k not in names]
    bad = [k for k in dropped if k in required]
    if bad:
        die("this TRL version has no %s option(s) in %s (versions: %s)" % (", ".join(bad), cls.__name__, versions()))
    for k in dropped:
        print("NOTE: %s has no option %r in this version; ignored" % (cls.__name__, k))
    return cls(**{k: v for k, v in kw.items() if k in names})


def load_bf16(path):
    import torch
    from transformers import AutoModelForCausalLM
    try:
        return AutoModelForCausalLM.from_pretrained(path, dtype=torch.bfloat16)
    except TypeError:
        return AutoModelForCausalLM.from_pretrained(path, torch_dtype=torch.bfloat16)


def merge_adapter(base_path, adapter_path, out_dir, tokenizer):
    """Merge a PEFT adapter into the bf16 base weights and save the whole model."""
    from peft import PeftModel
    import torch
    m = load_bf16(base_path)
    m = PeftModel.from_pretrained(m, adapter_path).merge_and_unload()
    os.makedirs(out_dir, exist_ok=True)
    m.save_pretrained(out_dir)
    tokenizer.save_pretrained(out_dir)
    del m
    torch.cuda.empty_cache()


def export_gguf(a, merged_dir, say):
    """GGUF + Modelfile in a child process: unsloth has to be imported before transformers."""
    if not a.gguf_list:
        return [], []
    cmd = [sys.executable, os.path.abspath(__file__), "--gguf-only", "--name", a.name, "--merged-model", merged_dir,
           "--gguf", ",".join(a.gguf_list)]
    if a.keep_intermediate:
        cmd.append("--keep-intermediate")
    say("exporting GGUF in a child process: %s" % " ".join(cmd))
    r = subprocess.run(cmd)
    if r.returncode != 0:
        return [], list(a.gguf_list)
    return list(a.gguf_list), []


def gguf_only(a):
    """Child process: Unsloth loads the merged folder and writes the GGUF files and the Modelfile."""
    from unsloth import FastLanguageModel  # before transformers
    import train as T  # same folder; its top level is standard library only
    merged = os.path.expanduser(a.merged_model)
    model, tokenizer = FastLanguageModel.from_pretrained(model_name=merged, max_seq_length=4096, load_in_4bit=False,
                                                         load_in_16bit=True, full_finetuning=False)
    gguf_dir = os.path.join(a.out, "gguf")
    failed = []
    for q in a.gguf_list:
        print("exporting GGUF %s" % q, flush=True)
        try:
            model.save_pretrained_gguf(gguf_dir, tokenizer, quantization_method=q)
        except Exception as e:
            failed.append(q)
            print("ERROR: GGUF export %s failed: %s" % (q, e))
    os.makedirs(gguf_dir, exist_ok=True)
    for f in T.find_ggufs(a.out):
        if os.path.dirname(os.path.abspath(f)) != os.path.abspath(gguf_dir):
            shutil.move(f, os.path.join(gguf_dir, os.path.basename(f)))
    found = T.find_ggufs(gguf_dir)
    if found and not a.keep_intermediate:
        for m in T.cleanup_export(gguf_dir, gguf_dir + "_gguf", [q.lower() for q in a.gguf_list]):
            print(m)
    found = T.find_ggufs(gguf_dir)
    q4 = [f for f in found if "q4_k_m" in os.path.basename(f).lower()]
    main_file = q4[0] if q4 else (found[0] if found else None)
    if main_file:
        with open(os.path.join(a.out, "Modelfile"), "w", encoding="utf-8") as f:
            f.write(T.modelfile_text(a.name, os.path.basename(main_file)))
        print("Modelfile written (FROM ./gguf/%s)" % os.path.basename(main_file))
    else:
        print("ERROR: no .gguf file was produced; no Modelfile written")
        sys.exit(1)
    if failed:
        sys.exit(1)


def train(a):
    t_start = time.time()
    os.makedirs(a.out, exist_ok=True)
    logf = open(os.path.join(a.out, "train.log"), "a", encoding="utf-8")

    def say(msg):
        print(msg, flush=True)
        logf.write(msg + "\n")
        logf.flush()

    tasks, skipped = hj.load_tasks(a.data)
    if not tasks:
        die("no usable rows in %s (%s)" % (a.data, skipped))
    indep, n_used, n_ign = ({}, 0, 0)
    if not a.no_indep:
        indep, n_used, n_ign = hj.load_indep(a.indep_dir or os.path.join(os.path.expanduser(a.repo), "corpus", "indep"))
    say("== %s: GRPO on %s ==" % (a.name, a.data))
    say("%d fn-style single-turn tasks (skipped rows: %s); independent tests: %d ok lines for %d ids (%d ignored)"
        % (len(tasks), dict(skipped) or "none", n_used, len(indep), n_ign))
    if a.rft_state:
        tasks, info = band_filter(tasks, os.path.expanduser(a.rft_state))
        say("--rft-state: kept %d tasks solved some but not all of the time (%s)" % (len(tasks), info))
        if len(tasks) < 50:
            say("WARNING: very few prompts left; GRPO will repeat them")
    if a.limit:
        tasks = tasks[:a.limit]
    if not tasks:
        die("no prompts left")

    judge = hj.Judge(a.repo, hua=a.hua, time_limit=a.judge_time_limit, build=False)
    import torch
    if not torch.cuda.is_available():
        die("no CUDA GPU visible to torch")
    from datasets import Dataset
    from transformers import AutoTokenizer, TrainerCallback
    try:
        from trl import GRPOConfig, GRPOTrainer
    except Exception as e:
        die("cannot import GRPOTrainer from trl (pip install -U trl): %s" % e)
    from peft import LoraConfig

    # 1. Start model: merge the SFT adapter into the base, or take the merged model as is.
    if a.adapter:
        adapter = os.path.expanduser(a.adapter)
        base_id = a.model_id or (MODEL_IDS[a.model] if a.model else None)
        if not base_id:
            try:
                base_id = json.load(open(os.path.join(adapter, "adapter_config.json")))["base_model_name_or_path"]
            except Exception as e:
                die("cannot tell the base model (give --model 4b|9b|27b): %s" % e)
        tok_src = adapter if os.path.isfile(os.path.join(adapter, "tokenizer_config.json")) else base_id
        tokenizer = AutoTokenizer.from_pretrained(tok_src)
        start = os.path.join(a.out, "sft_merged")
        if os.path.isfile(os.path.join(start, "config.json")):
            say("reusing %s" % start)
        else:
            say("merging adapter %s into %s -> %s (bf16)" % (adapter, base_id, start))
            merge_adapter(base_id, adapter, start, tokenizer)
    else:
        start = os.path.expanduser(a.merged_model)
        tokenizer = AutoTokenizer.from_pretrained(start)
    tok = getattr(tokenizer, "tokenizer", tokenizer)
    tok.padding_side = "left"  # TRL needs left padding for generation

    # 2. Prompts: Qwen3.5 template, thinking off; drop the ones that are too long.
    rows = build_prompt_rows(tasks, indep)
    kept, longest = [], 0
    for r in rows:
        try:
            text = tok.apply_chat_template(r["prompt"], tokenize=False, add_generation_prompt=True, enable_thinking=False)
        except TypeError:
            text = tok.apply_chat_template(r["prompt"], tokenize=False, add_generation_prompt=True)
        n = len(tok(text, add_special_tokens=False)["input_ids"])
        longest = max(longest, n)
        if n <= a.max_prompt_tokens:
            kept.append(r)
    say("prompts: %d kept, %d dropped for length (> %d tokens); longest %d" % (len(kept), len(rows) - len(kept), a.max_prompt_tokens, longest))
    if not kept:
        die("every prompt is longer than --max-prompt-tokens")
    dataset = Dataset.from_list(kept)

    # 3. Reward and trainer.
    reward = RewardFn(judge, workers=a.judge_workers, sample_path=os.path.join(a.out, "samples.jsonl"),
                      sample_every=a.sample_every)
    log_path = os.path.join(a.out, "reward_log.tsv")
    with open(log_path, "w", encoding="utf-8") as f:
        f.write("step\treward_mean\treward_std\tfrac_zero_std\tkl\tcompletion_len\n")
    state = {"rewards": []}

    class RewardLog(TrainerCallback):
        def on_log(self, args, st, control, logs=None, **kw):
            if not logs or "reward" not in logs:
                return
            g = lambda k: logs.get(k, float("nan"))  # noqa: E731
            state["rewards"].append(logs["reward"])
            with open(log_path, "a", encoding="utf-8") as f:
                f.write("%d\t%.4f\t%.4f\t%.3f\t%s\t%.1f\n" % (st.global_step, logs["reward"], g("reward_std"),
                                                              g("frac_reward_zero_std"), logs.get("kl", ""), g("completions/mean_length")))
            say("step %d: mean reward %.3f (std %.3f), zero-variance groups %s, mean length %.0f, judge cache hits %d/%d"
                % (st.global_step, logs["reward"], g("reward_std"), logs.get("frac_reward_zero_std", "?"),
                   g("completions/mean_length"), judge.hits, judge.hits + judge.misses))

    cfg = make_config(
        GRPOConfig, {"num_generations", "learning_rate", "beta", "max_completion_length"},
        output_dir=os.path.join(a.out, "trainer"), learning_rate=a.lr, beta=a.beta,
        num_generations=a.group_size, per_device_train_batch_size=a.batch, gradient_accumulation_steps=a.grad_accum,
        max_completion_length=a.max_completion, max_prompt_length=a.max_prompt_tokens,
        temperature=a.temperature, top_p=a.top_p, num_train_epochs=a.epochs, max_steps=a.max_steps,
        lr_scheduler_type="constant_with_warmup", warmup_steps=10, bf16=True, gradient_checkpointing=True,
        logging_steps=1, save_strategy="steps", save_steps=a.save_steps, save_total_limit=50, report_to="none",
        seed=a.seed, remove_unused_columns=False, chat_template_kwargs={"enable_thinking": False},
        use_vllm=not a.no_vllm, vllm_mode=a.vllm_mode, vllm_gpu_memory_utilization=a.vllm_gpu_mem,
        mask_truncated_completions=a.mask_truncated, **({"loss_type": a.loss_type} if a.loss_type else {}))
    peft_cfg = LoraConfig(r=a.rank, lora_alpha=a.alpha, lora_dropout=0.0, bias="none", task_type="CAUSAL_LM",
                          target_modules=[m for m in a.target_modules.split(",") if m])
    model = load_bf16(start)
    say("GRPO: group %d, batch %dx%d (= %d prompts per step), lr %g, beta %g, max completion %d, vLLM %s"
        % (a.group_size, a.batch, a.grad_accum, a.batch * a.grad_accum // a.group_size, a.lr, a.beta, a.max_completion,
           "off" if a.no_vllm else a.vllm_mode))
    try:
        trainer = GRPOTrainer(model=model, reward_funcs=[reward], args=cfg, train_dataset=dataset,
                              processing_class=tokenizer, peft_config=peft_cfg, callbacks=[RewardLog()])
    except Exception as e:
        die("could not build GRPOTrainer: %s: %s\nIf this is vLLM (Qwen3.5 needs a recent vLLM), try --no-vllm "
            "(slow) or a newer vllm/trl." % (type(e).__name__, e))
    t0 = time.time()
    try:
        trainer.train()
    except BaseException as e:
        say("ERROR: training stopped with %s: %s" % (type(e).__name__, e))
        try:
            trainer.model.save_pretrained(os.path.join(a.out, "lora"))
            say("saved the in-memory adapter to %s/lora; checkpoints are in %s/trainer" % (a.out, a.out))
        except Exception as e2:
            say("could not save the adapter: %s" % e2)
        raise
    steps = trainer.state.global_step
    say("training finished: %d steps, %.1f min" % (steps, (time.time() - t0) / 60))
    lora_dir = os.path.join(a.out, "lora")
    trainer.model.save_pretrained(lora_dir)
    tokenizer.save_pretrained(lora_dir)
    say("new LoRA adapter saved to %s (apply it on %s)" % (lora_dir, start))
    merged_dir = os.path.join(a.out, "merged")
    done, failed = finish_export(a, trainer.model, tokenizer, merged_dir, say)
    rw = state["rewards"]
    info = {"name": a.name, "data": os.path.abspath(a.data), "start": start, "tasks": len(kept), "steps": steps,
            "settings": {k: getattr(a, k) for k in ("group_size", "batch", "grad_accum", "lr", "beta", "max_completion", "temperature",
                                                     "top_p", "epochs", "max_steps", "rank", "alpha", "seed", "judge_time_limit", "rft_state")},
            "reward_first10_mean": sum(rw[:10]) / max(1, len(rw[:10])), "reward_last10_mean": sum(rw[-10:]) / max(1, len(rw[-10:])),
            "judge_cache_hits": judge.hits, "judge_cache_misses": judge.misses, "judge_timeouts": reward.timeouts,
            "gguf_done": done, "gguf_failed": failed, "wall_seconds": round(time.time() - t_start, 1), "versions": versions()}
    with open(os.path.join(a.out, "run.json"), "w", encoding="utf-8") as f:
        json.dump(info, f, indent=2)
    say("run.json written; total %.1f min" % (info["wall_seconds"] / 60))
    judge.close()
    if not a.keep_intermediate and not failed:
        for d in (os.path.join(a.out, "trainer"), os.path.join(a.out, "sft_merged")):
            if os.path.isdir(d):
                shutil.rmtree(d, ignore_errors=True)
                say("deleted %s (--keep-intermediate keeps it; needed for --export-checkpoint)" % d)
    if failed:
        die("GGUF export failed for: %s (merged model in %s is fine)" % (", ".join(failed), merged_dir))


def finish_export(a, peft_model, tokenizer, merged_dir, say):
    say("merging the new adapter into the weights -> %s" % merged_dir)
    merged = peft_model.merge_and_unload()
    os.makedirs(merged_dir, exist_ok=True)
    merged.save_pretrained(merged_dir)
    tokenizer.save_pretrained(merged_dir)
    say("merged 16-bit model saved to %s" % merged_dir)
    return export_gguf(a, merged_dir, say)


def export_checkpoint(a):
    """Merge trainer/checkpoint-N onto OUT/sft_merged (or --merged-model) and export, no training."""
    def say(m):
        print(m, flush=True)

    base = os.path.expanduser(a.merged_model) if a.merged_model else os.path.join(a.out, "sft_merged")
    if not os.path.isfile(os.path.join(base, "config.json")):
        die("start model not found: %s (it is kept only with --keep-intermediate; give --merged-model)" % base)
    from transformers import AutoTokenizer
    tokenizer = AutoTokenizer.from_pretrained(base)
    merged_dir = os.path.join(a.out, "merged")
    say("merging %s onto %s -> %s" % (a.export_checkpoint, base, merged_dir))
    merge_adapter(base, os.path.expanduser(a.export_checkpoint), merged_dir, tokenizer)
    done, failed = export_gguf(a, merged_dir, say)
    if failed:
        die("GGUF export failed")


def main():
    a = parse_args()
    if a.self_test:
        sys.exit(self_test(a))
    if a.gguf_only:
        gguf_only(a)
        return
    if a.export_checkpoint:
        export_checkpoint(a)
        return
    train(a)


if __name__ == "__main__":
    main()
