"""Compare plain CPython vs compiled Hooah across 4 workloads (time & peak memory)."""
import ctypes
import ctypes.wintypes as wt
import hashlib
import json
import os
import statistics
import subprocess
import sys
import time


class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
    _fields_ = [
        ("cb", wt.DWORD),
        ("PageFaultCount", wt.DWORD),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
    ]


def sha256_file(path):
    if not os.path.isfile(path):
        return "missing"
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 16):
            h.update(chunk)
    return h.hexdigest()


def run_measured(cmd, cwd):
    t0 = time.perf_counter()
    proc = subprocess.Popen(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    out, err = proc.communicate()
    dt = time.perf_counter() - t0
    pmc = PROCESS_MEMORY_COUNTERS(cb=ctypes.sizeof(PROCESS_MEMORY_COUNTERS))
    peak_bytes = 0
    if sys.platform == "win32":
        ok = ctypes.windll.psapi.GetProcessMemoryInfo(int(proc._handle), ctypes.byref(pmc), pmc.cb)
        if ok:
            peak_bytes = int(pmc.PeakWorkingSetSize)
    return proc.returncode, out.strip(), err.strip(), dt * 1000.0, peak_bytes / (1024.0 * 1024.0)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    repo = os.path.abspath(os.path.join(here, "..", "..", ".."))
    hua_cmd = os.path.join(repo, "hua.cmd" if os.name == "nt" else "hua.sh")
    hua_exe = os.path.join(repo, "bin", "hua.exe" if os.name == "nt" else "hua")
    build_dir = os.path.join(repo, "build", "bench")
    os.makedirs(build_dir, exist_ok=True)

    reps = int(sys.argv[1]) if len(sys.argv) > 1 else 5

    sample_file = os.path.join(build_dir, "bench_input.txt")
    levels = ("INFO", "WARN", "ERR", "INFO")
    with open(sample_file, "w", encoding="utf-8") as f:
        for i in range(40000):
            f.write(f"svc-{i % 9}|{levels[i % 4]}|{(i * 17) % 500}|user-{i % 131}\n")

    workloads = [
        ("w1_loops_math", "Loops & math", []),
        ("w2_text", "Text processing", []),
        ("w3_files", "File reading (40k lines)", [sample_file]),
        ("w4_maps_lists", "Maps & lists", []),
    ]

    meta = {
        "python": sys.version.split()[0],
        "reps": reps,
        "hua_exe_sha256": sha256_file(hua_exe),
        "compiler_c_sha256": sha256_file(os.path.join(repo, "build", "bootstrap", "gen1.c")),
        "hua_rt_c_sha256": sha256_file(os.path.join(repo, "compiler", "runtime", "hua_rt.c")),
    }
    print("META:", json.dumps(meta), flush=True)

    rows = []
    for stem, label, extra_args in workloads:
        hua_src = os.path.join(here, f"{stem}.hua")
        py_src = os.path.join(here, f"{stem}.py")
        out_c = os.path.join(build_dir, f"{stem}.c")
        out_exe = os.path.join(build_dir, f"{stem}.exe")

        t_hg0 = time.perf_counter()
        rc_hg = subprocess.run([hua_exe, "build", hua_src, out_c], cwd=repo, capture_output=True, text=True)
        hua_codegen_ms = (time.perf_counter() - t_hg0) * 1000.0
        if rc_hg.returncode != 0:
            raise RuntimeError(f"{stem} hua build failed: {rc_hg.stderr or rc_hg.stdout}")

        t_comp0 = time.perf_counter()
        rc_comp = subprocess.run([hua_cmd, "build", hua_src, "-o", out_exe], cwd=repo, capture_output=True, text=True)
        compile_total_ms = (time.perf_counter() - t_comp0) * 1000.0
        if rc_comp.returncode != 0:
            raise RuntimeError(f"{stem} cl build failed: {rc_comp.stderr or rc_comp.stdout}")

        # 1 warmup each
        run_measured([sys.executable, py_src, *extra_args], repo)
        run_measured([out_exe, *extra_args], repo)

        py_times, py_mems, py_outs = [], [], []
        hua_times, hua_mems, hua_outs = [], [], []
        for _ in range(reps):
            rc_p, out_p, err_p, dt_p, mem_p = run_measured([sys.executable, py_src, *extra_args], repo)
            if rc_p != 0:
                raise RuntimeError(f"{stem}.py failed: {err_p}")
            py_times.append(dt_p)
            py_mems.append(mem_p)
            py_outs.append(out_p)

            rc_h, out_h, err_h, dt_h, mem_h = run_measured([out_exe, *extra_args], repo)
            if rc_h != 0:
                raise RuntimeError(f"{stem}.exe failed: {err_h}")
            hua_times.append(dt_h)
            hua_mems.append(mem_h)
            hua_outs.append(out_h)

        match = (len(set(py_outs)) == 1 and len(set(hua_outs)) == 1 and py_outs[0] == hua_outs[0])
        if not match:
            raise RuntimeError(f"{stem} output mismatch: py={py_outs[0]!r} vs hua={hua_outs[0]!r}")

        row = {
            "workload": stem,
            "label": label,
            "output": hua_outs[0],
            "compile_hua_ms": round(hua_codegen_ms, 1),
            "compile_total_ms": round(compile_total_ms, 1),
            "py_mean_ms": round(statistics.mean(py_times), 2),
            "hua_mean_ms": round(statistics.mean(hua_times), 2),
            "speedup_x": round(statistics.mean(py_times) / max(1e-6, statistics.mean(hua_times)), 2),
            "py_peak_mib": round(statistics.mean(py_mems), 2),
            "hua_peak_mib": round(statistics.mean(hua_mems), 2),
        }
        rows.append(row)
        print(
            f"{stem:15s} | compile={row['compile_total_ms']:6.1f}ms (hua={row['compile_hua_ms']:5.1f}ms) | "
            f"py={row['py_mean_ms']:6.2f}ms ({row['py_peak_mib']:5.2f}MiB) | "
            f"hua={row['hua_mean_ms']:6.2f}ms ({row['hua_peak_mib']:5.2f}MiB) | "
            f"speedup={row['speedup_x']:5.2f}x | out={row['output']}",
            flush=True,
        )

    out_name = sys.argv[2] if len(sys.argv) > 2 else "before_fix_results.json"
    out_json = os.path.join(build_dir, out_name)
    with open(out_json, "w", encoding="utf-8") as f:
        json.dump({"meta": meta, "rows": rows}, f, indent=2)


if __name__ == "__main__":
    main()
