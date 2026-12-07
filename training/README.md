# Training

Scripts used to teach local models to write Hooah and to measure how well they do. Nothing here is needed to use the language or build the compiler.

## Layout

| Folder | What it is |
|---|---|
| `scripts/` | Data builders (`build_*_data.py`), fine-tuning (`train.py`, `rft.py`, `dpo.py`, `grpo.py`, `merge_rft.py`) and evaluation (`eval_val104.py`, `hua_judge.py`) |
| `lambda/` | A kit that runs those scripts on one rented H100 from a Windows PC: `setup`, `start`, `status`, `fetch`, `stop-job` |

The scripts are copied flat into one folder on the GPU machine (they import each other), so they live together in `scripts/`.

## Requirements

- A working `hua` compiler (see the top-level README). The judge compiles and runs every model answer with it.
- Python 3.10+, with Unsloth, TRL, transformers and torch for training, and vLLM for serving.
- For the cloud kit: an SSH key and a Lambda Cloud account. Billing continues until you terminate the instance in the Lambda dashboard.

## Pieces

- Data: `scripts/build_repair_data.py` and `scripts/build_capability_data.py` build the training sets from compiler-checked programs.
- Training: `scripts/train.py` is supervised fine-tuning. `rft.py`, `dpo.py` and `grpo.py` are the later rounds.
- Evaluation: `scripts/eval_val104.py` scores a model on the 104-task validation set. `hua_judge.py` is the compile-and-run judge it uses.
- Cloud: see `lambda/README.md`.

Training data and model weights are not in this repository.
