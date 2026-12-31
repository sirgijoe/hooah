# LLM Cold-Write & Token-Efficiency Eval

Measures **first-try pass rate**, **token count**, and **runtime** across 10 realistic tasks (`tasks.json`) in Hooah vs Python.

## Usage

Generate a cold-write prompt (includes `hua fm --brief`):
```sh
python examples/benchmarks/llm_eval/grade.py --prompt t01_csv_totals
```

Grade a folder of solutions (`<task_id>.hua` or `<task_id>.py`):
```sh
python examples/benchmarks/llm_eval/grade.py --dir path/to/hua_solutions --lang hua
python examples/benchmarks/llm_eval/grade.py --dir path/to/py_solutions --lang py
```

Uses `tiktoken` (`cl100k_base`) when installed, falling back to a calibrated BPE-style tokenizer otherwise.
