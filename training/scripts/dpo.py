"""Train F8 preferences against precomputed scores from the frozen F6 adapter."""
import argparse
from collections import Counter
import hashlib
import json
import math
import os
from pathlib import Path
import sys
import tempfile
import time

from train import find_ggufs, modelfile_text, render

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "corpus/tools"))
from build_f8 import FORBIDDEN, OUT, cap_pairs, read_rows, summary

BASE = "unsloth/Qwen3.5-4B"
CAP = 2048
DEFAULT_MAX_LENGTH = 1536
DEFAULT_MAX_PROMPT_LENGTH = 1024
CUDA_MIB = 10240
OUTPUT_ROOT = Path.home() / "hooah-train/out"
F6 = OUTPUT_ROOT / "hooah-f6dry-4b-s2/lora"
REFERENCE_ADAPTER = "f6_reference"
REF_COLUMNS = ("ref_chosen_logps", "ref_rejected_logps")


def prepare(tokenizer, max_length=CAP, max_prompt_length=None, pairs=OUT):
    rows = read_rows(pairs)
    ids = set()
    for row in rows:
        roles = [m["role"] for m in row["prompt"]]
        if (row["id"] in ids or not row["code"] or not row["chosen"].strip()
                or not row["rejected"].strip() or row["chosen"].strip() == row["rejected"].strip()):
            raise ValueError(f"invalid or duplicate pair {row['id']}")
        ids.add(row["id"])
        if row["kind"] == "repair":
            if roles != ["system", "user", "assistant", "user"] or row["prompt"][2]["content"] != row["rejected"]:
                raise ValueError(f"wrong answer was not repeated verbatim in {row['id']}")
            feedback = row["prompt"][-1]["content"]
            if any(text not in feedback for text in (f"error[{row['code']}]", "\nRule: ", "\nValid form: ")):
                raise ValueError(f"repair feedback lacks its code or contract in {row['id']}")
        elif row["kind"] != "harvest" or roles != ["system", "user"]:
            raise ValueError(f"bad pair kind or prompt in {row['id']}")
        for text in [m["content"] for m in row["prompt"]] + [row["chosen"], row["rejected"]]:
            if any(marker in text for marker in FORBIDDEN):
                raise ValueError(f"chat control marker in {row['id']}")
    if max(Counter(r["code"] for r in rows).values(), default=1) * 4 > len(rows):
        raise ValueError("input exceeds the 25% per-code cap")

    def size(text):
        return len(tokenizer(text, add_special_tokens=False)["input_ids"])

    if tokenizer.eos_token_id is None:
        raise ValueError("F6 tokenizer has no EOS id")
    prepared, lengths, overlong = {}, {}, Counter()
    for row in rows:
        prompt = render(tokenizer, row["prompt"], generation=True)
        # TRL tokenizes these three strings independently and appends one EOS to each response.
        counts = [size(prompt), size(row["chosen"]) + 1, size(row["rejected"]) + 1]
        if counts[0] + max(counts[1:]) > CAP:
            overlong[row["kind"]] += 1
            continue
        prepared[row["id"]] = {"prompt": prompt, "chosen": row["chosen"], "rejected": row["rejected"]}
        lengths[row["id"]] = counts
    within_limit = [r for r in rows if r["id"] in prepared]
    kept = cap_pairs(within_limit)
    baseline_count = len(kept)
    compact_drops = Counter()
    compact_recapped = 0
    if max_length < CAP or max_prompt_length is not None:
        short = []
        for row in kept:
            prompt, chosen, rejected = lengths[row["id"]]
            if prompt + max(chosen, rejected) > max_length or (
                max_prompt_length is not None and prompt > max_prompt_length
            ):
                compact_drops[row["kind"]] += 1
            else:
                short.append(row)
        kept = cap_pairs(short)
        compact_recapped = len(short) - len(kept)
    if {r["kind"] for r in kept} != {"harvest", "repair"}:
        raise ValueError("both pair kinds must survive the token and diagnostic caps")
    stats = {**summary(kept), "max_seq_length": max_length, "max_prompt_length": max_prompt_length,
             "additional_dropped_pairs": baseline_count - len(kept),
             "additional_overlong_by_kind": dict(compact_drops), "additional_recapped": compact_recapped}
    print(json.dumps({"input": summary(rows), "usable": stats,
                      "overlong_by_kind": dict(overlong), "recapped": len(within_limit) - baseline_count}, indent=2))
    return [prepared[r["id"]] for r in kept], [lengths[r["id"]] for r in kept], stats



def verify_adapters(model, tokenizer, adapter, checkpoint_hash, examples, tokenize_pair):
    import torch
    from peft import get_peft_model_state_dict, set_peft_model_state_dict
    from safetensors.torch import load_file

    checkpoint = adapter / "adapter_model.safetensors"
    saved = load_file(checkpoint)
    policy = get_peft_model_state_dict(model, adapter_name="default")
    if policy.keys() != saved.keys() or any(
        value.dtype != saved[key].dtype or not torch.equal(value.cpu(), saved[key])
        for key, value in policy.items()
    ):
        raise RuntimeError("the policy does not exactly match the F6 checkpoint")
    model.load_adapter(str(adapter), adapter_name=REFERENCE_ADAPTER, is_trainable=False)
    if sha256(checkpoint) != checkpoint_hash:
        raise RuntimeError("F6 checkpoint changed during adapter initialization")
    reference = get_peft_model_state_dict(model, adapter_name=REFERENCE_ADAPTER)
    if reference.keys() != saved.keys():
        raise RuntimeError("the F6 reference has different adapter tensor names")
    differing = [key for key, value in reference.items() if not torch.equal(value.cpu(), saved[key])]
    if differing:
        rounded = sum(torch.equal(reference[key].cpu(), saved[key].bfloat16().to(reference[key].dtype))
                      for key in differing)
        print(f"Direct reference load changed {len(differing)}/{len(saved)} tensors; "
              f"{rounded} match a BF16 round trip. Restoring exact checkpoint tensors.", flush=True)
        set_peft_model_state_dict(model, saved, adapter_name=REFERENCE_ADAPTER)
        reference = get_peft_model_state_dict(model, adapter_name=REFERENCE_ADAPTER)
    if reference.keys() != saved.keys() or any(
        value.dtype != policy[key].dtype or not torch.equal(value, policy[key])
        for key, value in reference.items()
    ):
        raise RuntimeError("the reference does not exactly match the verified F6 policy")

    adapter_dtypes = sorted({str(value.dtype) for value in policy.values()})
    base_dtypes = sorted({str(value.dtype) for name, value in model.named_parameters() if "lora_" not in name})
    quantized = any(getattr(model, name, False) for name in ("is_loaded_in_4bit", "is_loaded_in_8bit", "is_quantized"))
    print(f"Shared base {BASE}: dtypes={base_dtypes}; quantized={quantized}; both adapters={adapter_dtypes}", flush=True)
    if quantized or "torch.bfloat16" not in base_dtypes:
        raise RuntimeError("F8 requires the shared non-quantized BF16 base")
    print(f"Policy and reference checkpoint: {checkpoint}\nSHA256: {checkpoint_hash}", flush=True)
    template_hash = hashlib.sha256(tokenizer.chat_template.encode("utf-8")).hexdigest()
    print(f"Shared tokenizer: {adapter}; tokenizer.json SHA256={sha256(adapter / 'tokenizer.json')}; "
          f"chat template SHA256={template_hash}; thinking off", flush=True)
    del saved, policy, reference

    def response_log_probs(prompt, completion):
        ids = torch.tensor([prompt + completion], device=model.get_input_embeddings().weight.device)
        with torch.inference_mode(), torch.autocast(device_type="cuda", dtype=torch.bfloat16):
            logits = model(input_ids=ids, use_cache=False, logits_to_keep=len(completion) + 1).logits
            scores = logits[0, -len(completion)-1:-1]
            labels = ids[0, -len(completion):]
            chunks = []
            for part, target in zip(scores.split(64), labels.split(64), strict=True):
                part = part.float()
                chunks.append((part.gather(1, target[:, None]).squeeze(1) - part.logsumexp(-1)).cpu())
        return torch.cat(chunks)

    if len(examples) < 3:
        raise RuntimeError("the F8 parity check needs three preference pairs")
    model.eval()
    for name in ("default", REFERENCE_ADAPTER):
        if model.peft_config[name].lora_dropout != 0:
            raise RuntimeError(f"dropout must be zero in {name}")
    if any(module.training for module in model.modules()):
        raise RuntimeError("both adapters must run with the shared model in eval mode")
    print("Parity comparison: eval mode, LoRA dropout=0, BF16 autocast, identical input token IDs.", flush=True)
    maximum = 0.0
    try:
        for index, example in enumerate(examples[:3], 1):
            tokens = tokenize_pair(example, tokenizer, add_special_tokens=False)
            comparisons = []
            for side in ("chosen", "rejected"):
                model.set_adapter("default")
                first = response_log_probs(tokens["prompt_input_ids"], tokens[f"{side}_input_ids"])
                model.set_adapter(REFERENCE_ADAPTER)
                second = response_log_probs(tokens["prompt_input_ids"], tokens[f"{side}_input_ids"])
                diff = float((first - second).abs().max())
                if not math.isfinite(diff):
                    raise RuntimeError(f"non-finite adapter comparison on pair {index} {side}")
                maximum = max(maximum, diff)
                comparisons.append(f"{side}={diff:.9g}")
            print(f"Pair {index} max per-token log-prob delta: {', '.join(comparisons)}", flush=True)
    finally:
        model.set_adapter("default")
    if maximum > 1e-3:
        raise RuntimeError(f"initial F6 log-prob parity failed: {maximum:.9g} > 0.001")
    print(f"F6 adapter parity passed; max per-token log-prob delta={maximum:.9g}", flush=True)


def sha256(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--self-test", action="store_true", help="validate pairs and count tokens using the saved F6 tokenizer, without loading model weights")
    ap.add_argument("--check-adapters", action="store_true", help="verify three pairs on CUDA and exit without training")
    ap.add_argument("--check-trainer", action="store_true", help="initialize the text trainer, score a reference batch, and exit")
    ap.add_argument("--name", default="hooah-f8dpo-4b-s2")
    ap.add_argument("--pairs", type=Path, default=OUT, help="explicit preference-pair JSONL")
    ap.add_argument("--output-root", type=Path, default=OUTPUT_ROOT, help="directory for new training runs")
    ap.add_argument("--warmup-steps", type=int, default=10, help="optimizer warmup steps")
    ap.add_argument("--f6-adapter", type=Path, default=F6)
    ap.add_argument("--max-steps", type=int, default=-1, help="positive for a short training smoke run")
    ap.add_argument("--max-length", type=int, default=DEFAULT_MAX_LENGTH,
                    help="maximum tokens for a prompt plus either completion (default 1536)")
    ap.add_argument("--max-prompt-length", type=int,
                    help="drop intact pairs whose prompt exceeds this limit (default 1024 at max length 1536)")
    ap.add_argument("--gguf", action="store_true", help="export q4_k_m and write the Ollama Modelfile")
    args = ap.parse_args()
    adapter = args.f6_adapter.resolve()
    cfg = json.loads((adapter / "adapter_config.json").read_text(encoding="utf-8"))
    if cfg["base_model_name_or_path"] != BASE:
        ap.error(f"F8 expects an F6 adapter on {BASE}")
    if args.max_steps == 0 or args.max_steps < -1:
        ap.error("--max-steps must be positive or -1")
    if args.warmup_steps < 0:
        ap.error("--warmup-steps cannot be negative")
    if not 2 <= args.max_length <= CAP:
        ap.error(f"--max-length must be between 2 and {CAP}")
    if args.max_prompt_length is None and args.max_length == DEFAULT_MAX_LENGTH:
        args.max_prompt_length = DEFAULT_MAX_PROMPT_LENGTH
    if args.max_prompt_length is not None and not 1 <= args.max_prompt_length < args.max_length:
        ap.error("--max-prompt-length must be positive and below --max-length")
    if Path(args.name).name != args.name or args.name in ("", ".", ".."):
        ap.error("--name must be a directory name")
    os.environ.setdefault("PYTORCH_CUDA_ALLOC_CONF", "expandable_segments:True")
    os.environ.setdefault("UNSLOTH_FUSED_PREFERENCE_LOSS", "1")
    if not args.self_test:
        # Unsloth must patch the stack before transformers and TRL are imported.
        from unsloth import FastLanguageModel, PatchDPOTrainer
        PatchDPOTrainer()
    from transformers import AutoTokenizer
    tokenizer = AutoTokenizer.from_pretrained(str(adapter), local_files_only=True)
    examples, lengths, stats = prepare(tokenizer, args.max_length, args.max_prompt_length, args.pairs.resolve(strict=True))
    if args.self_test:
        print(f"F8 self-test passed: {len(examples)} complete preference pairs at cap {args.max_length}; "
              f"{stats['additional_dropped_pairs']} dropped versus the {CAP}-token run; no model weights loaded")
        return

    import torch
    from datasets import Dataset
    from transformers import TrainerCallback
    from trl import DPOConfig, DPOTrainer

    if not torch.cuda.is_available():
        raise RuntimeError("F8 requires a CUDA GPU")
    for device in range(torch.cuda.device_count()):
        total = torch.cuda.get_device_properties(device).total_memory
        torch.cuda.set_per_process_memory_fraction(min(1.0, CUDA_MIB * 1024**2 / total), device)
        torch.cuda.reset_peak_memory_stats(device)

    stem = args.output_root.resolve() / args.name
    if not (args.check_adapters or args.check_trainer) and stem.exists():
        ap.error(f'output folder already exists: {stem}; choose a new --name')
    checkpoint_hash = sha256(adapter / 'adapter_model.safetensors')
    started = time.monotonic()
    model, _ = FastLanguageModel.from_pretrained(
        model_name=str(adapter), max_seq_length=args.max_length, load_in_4bit=False,
        load_in_16bit=True, full_finetuning=False, use_gradient_checkpointing="unsloth",
    )
    # Unsloth may otherwise omit logits on eval-only forwards.
    old_logits = os.environ.get("UNSLOTH_RETURN_LOGITS")
    os.environ["UNSLOTH_RETURN_LOGITS"] = "1"
    try:
        verify_adapters(model, tokenizer, adapter, checkpoint_hash, examples, DPOTrainer.tokenize_row)
    finally:
        if old_logits is None:
            os.environ.pop("UNSLOTH_RETURN_LOGITS", None)
        else:
            os.environ["UNSLOTH_RETURN_LOGITS"] = old_logits
    if args.check_adapters:
        return
    model.train()
    torch.cuda.empty_cache()
    scratch = tempfile.TemporaryDirectory(prefix="hooah-f8-trainer-") if args.check_trainer else None
    if scratch is None:
        stem.mkdir(parents=True, exist_ok=False)

    class TextDPOTrainer(DPOTrainer):
        def _prepare_dataset(self, dataset, processing_class, args, dataset_name):
            # Qwen3.5's architecture also accepts images. F8 uses rendered
            # text and shares its tokenizer with the adapter parity check.
            self.is_vision_model = False
            return super()._prepare_dataset(dataset, processing_class, args, dataset_name)

        def get_train_dataloader(self):
            if self.ref_adapter_name is None:
                return super().get_train_dataloader()
            # TRL scores the frozen adapter and attaches the two reference columns here.
            allocated = torch.cuda.memory_allocated()
            training = self.model.training
            self.model.eval()
            try:
                dataloader = super().get_train_dataloader()
            finally:
                self.model.train(training)
            if self.ref_model is not None or not all(
                column in self.train_dataset.column_names
                and all(math.isfinite(score) for score in self.train_dataset[column])
                for column in REF_COLUMNS
            ):
                raise RuntimeError("F8 requires finite precomputed F6 scores and a shared base model")
            self.model.set_adapter("default")
            self.model.delete_adapter(REFERENCE_ADAPTER)
            self.ref_adapter_name = None
            self.args.ref_adapter_name = None
            torch.cuda.empty_cache()
            freed_mib = (allocated - torch.cuda.memory_allocated()) / 1024**2
            print(f"Precomputed F6 scores for {len(self.train_dataset)} pairs. "
                  f"Released the reference adapter before training ({freed_mib:+.0f} MiB net freed).", flush=True)
            return dataloader

        def compute_ref_log_probs(self, batch):
            if self.ref_adapter_name is None:
                raise RuntimeError("a DPO batch is missing precomputed F6 reference scores")
            return super().compute_ref_log_probs(batch)

    class PeakMemory(TrainerCallback):
        def __init__(self):
            self.steps = []

        def on_step_begin(self, args, state, control, **kwargs):
            if state.global_step < 10:
                for device in range(torch.cuda.device_count()):
                    torch.cuda.reset_peak_memory_stats(device)

        def on_step_end(self, args, state, control, **kwargs):
            if state.global_step <= 10:
                allocated, reserved = [
                    [round(read(i) / 1024**2) for i in range(torch.cuda.device_count())]
                    for read in (torch.cuda.max_memory_allocated, torch.cuda.max_memory_reserved)
                ]
                self.steps.append({"step": state.global_step, "allocated_mib": allocated, "reserved_mib": reserved})
                print(f"Step {state.global_step} peak CUDA MiB per GPU: "
                      f"allocated={allocated}, reserved={reserved} (budget={CUDA_MIB})", flush=True)

    config = DPOConfig(
        output_dir=scratch.name if scratch else str(stem / "trainer"), max_length=args.max_length,
        max_prompt_length=args.max_prompt_length,
        max_completion_length=None, ref_adapter_name=REFERENCE_ADAPTER, model_adapter_name="default",
        precompute_ref_log_probs=True, precompute_ref_batch_size=1, use_logits_to_keep=True,
        bf16=True, gradient_checkpointing=True, optim="adamw_8bit",
        per_device_train_batch_size=1, gradient_accumulation_steps=8,
        num_train_epochs=1, max_steps=args.max_steps, learning_rate=5e-6, beta=0.1,
        seed=2, warmup_steps=args.warmup_steps, logging_steps=5, save_strategy="epoch", report_to="none",
    )
    peak_memory = PeakMemory()
    trainer = TextDPOTrainer(model=model, args=config, train_dataset=Dataset.from_list(examples),
                             processing_class=tokenizer, callbacks=[peak_memory])
    if trainer.ref_adapter_name != REFERENCE_ADAPTER:
        raise RuntimeError("trainer did not retain the F6 reference adapter")
    for row, expected in zip(trainer.train_dataset, lengths, strict=True):
        actual = [len(row[key]) for key in ("prompt_input_ids", "chosen_input_ids", "rejected_input_ids")]
        if actual != expected:
            raise RuntimeError(f"trainer changed the token lengths: {actual} vs {expected}")
    trainable = [name for name, value in model.named_parameters() if value.requires_grad]
    if not trainable or any(".default." not in name for name in trainable):
        raise RuntimeError("F8 must train only the policy adapter")
    if scratch is not None:
        try:
            trainer.model.eval()
            batch = trainer._prepare_inputs(trainer.data_collator([trainer.train_dataset[0]]))
            scores = trainer.compute_ref_log_probs(batch)
            if len(scores) != 2 or any(not torch.isfinite(score).all().item() for score in scores):
                raise RuntimeError("text-only DPO reference smoke check produced invalid scores")
            print(f"F8 trainer check passed: {len(trainer.train_dataset)} text pairs and one finite reference batch.")
        finally:
            scratch.cleanup()
        return
    trainer.train()
    peaks = [max(round(torch.cuda.max_memory_allocated(i) / 1024**2),
                 *(step["allocated_mib"][i] for step in peak_memory.steps)) for i in range(torch.cuda.device_count())]
    print(f"training peak allocated MiB per GPU: {peaks}")
    model.save_pretrained(str(stem / "lora"))
    tokenizer.save_pretrained(str(stem / "lora"))
    if args.gguf:
        model.save_pretrained_gguf(str(stem / "gguf"), tokenizer, quantization_method="q4_k_m")
        for path in map(Path, find_ggufs(str(stem))):
            if path.parent != stem / "gguf":
                path.replace(stem / "gguf" / path.name)
        files = [Path(p) for p in find_ggufs(str(stem / "gguf")) if "q4_k_m" in Path(p).name.lower()]
        if len(files) != 1:
            raise RuntimeError("expected one q4_k_m GGUF")
        (stem / "Modelfile").write_text(modelfile_text(args.name, files[0].name), encoding="utf-8")
    info = {**stats, "model_id": BASE, "f6_adapter": str(adapter), "f6_adapter_sha256": checkpoint_hash,
            "pairs_sha256": sha256(args.pairs.resolve(strict=True)), "seed": 2,
            "warmup_steps": args.warmup_steps, "learning_rate": 5e-6,
            "cuda_memory_limit_mib": CUDA_MIB, "peak_cuda_mib": peaks,
            "first_step_cuda_peaks": peak_memory.steps,
            "training_on": "DPO completion pairs with precomputed frozen starting-adapter reference scores",
            "steps": trainer.state.global_step, "wall_seconds": round(time.monotonic() - started, 1)}
    (stem / "run.json").write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(info, indent=2))


if __name__ == "__main__":
    main()

