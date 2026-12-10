#!/usr/bin/env python3
"""Chart D benchmark: PyTorch (single + batched) and NumPy on the same host & inputs.

Appends rows to results/results.csv alongside the C++ Step 1 and Step 4 measurements.
"""

from __future__ import annotations

import csv
import pathlib
import subprocess
import sys
import time

import numpy as np
import torch

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "train"))

from features import build_dataset  # noqa: E402
from train import CKPT_DIR, make_mlp  # noqa: E402

GOLDEN_CSV = REPO_ROOT / "data" / "golden.csv"
RESULTS_CSV = REPO_ROOT / "results" / "results.csv"


def load_golden_features() -> tuple[np.ndarray, np.ndarray]:
    feats: list[list[float]] = []
    expected: list[list[float]] = []
    with GOLDEN_CSV.open("r", encoding="utf-8", newline="") as f:
        reader = csv.reader(f)
        next(reader)  # header
        for row in reader:
            feats.append([float(x) for x in row[8:20]])
            expected.append([float(x) for x in row[20:23]])
    return np.array(feats, dtype=np.float32), np.array(expected, dtype=np.float32)


def measure_import_torch_ms() -> float:
    t0 = time.perf_counter()
    subprocess.run([sys.executable, "-c", "import torch"], check=True)
    return (time.perf_counter() - t0) * 1000.0


def main() -> None:
    commit = sys.argv[1] if len(sys.argv) > 1 else "dev"
    ckpt = torch.load(CKPT_DIR / "mlp_32.pt", weights_only=False)
    model = make_mlp(32)
    model.load_state_dict(ckpt["state_dict"])
    model.eval()

    x_mean: np.ndarray = ckpt["x_mean"]
    x_inv_std: np.ndarray = ckpt["x_inv_std"]
    w1 = ckpt["state_dict"]["0.weight"].numpy().T.copy()  # (12, 32)
    b1 = ckpt["state_dict"]["0.bias"].numpy().copy()
    w2 = ckpt["state_dict"]["2.weight"].numpy().T.copy()  # (32, 32)
    b2 = ckpt["state_dict"]["2.bias"].numpy().copy()
    w3 = ckpt["state_dict"]["4.weight"].numpy().T.copy()  # (32, 3)
    b3 = ckpt["state_dict"]["4.bias"].numpy().copy()

    x_golden_raw, expected = load_golden_features()
    x_golden_norm = (x_golden_raw - x_mean) * x_inv_std

    # 1. Verify NumPy matches PyTorch golden outputs to < 1e-5 before recording numbers.
    def numpy_forward(x_raw: np.ndarray) -> np.ndarray:
        xn = (x_raw - x_mean) * x_inv_std
        h1 = np.maximum(xn @ w1 + b1, 0.0)
        h2 = np.maximum(h1 @ w2 + b2, 0.0)
        out = h2 @ w3 + b3
        out[0] = 1.0 / (1.0 + np.exp(-np.clip(out[0], -60.0, 60.0)))
        return out

    max_err = max(float(np.max(np.abs(numpy_forward(x_golden_raw[i]) - expected[i]))) for i in range(len(x_golden_raw)))
    assert max_err < 1e-5, f"NumPy golden check failed: {max_err}"
    print(f"[golden] numpy_single max_err={max_err:.2e}")

    # 2. PyTorch single-input (CPU, torch.no_grad())
    tensors = [torch.from_numpy(x_golden_norm[i : i + 1]) for i in range(len(x_golden_norm))]
    with torch.no_grad():
        for i in range(100):
            _ = model(tensors[i % len(tensors)])
        samples_pt_single = []
        for i in range(2000):
            t0 = time.perf_counter_ns()
            out = model(tensors[i % len(tensors)])
            _ = torch.sigmoid(out[0, 0]).item()
            t1 = time.perf_counter_ns()
            samples_pt_single.append(t1 - t0)
    samples_pt_single.sort()
    pt_single_med = float(samples_pt_single[len(samples_pt_single) // 2])
    pt_single_p99 = float(samples_pt_single[(len(samples_pt_single) * 99) // 100])

    # 3. PyTorch batched over all 2025 rows (reported per input!)
    ds = build_dataset()
    x_2025_norm = (ds.X[ds.years == 2025] - x_mean) * x_inv_std
    n_2025 = len(x_2025_norm)
    t_2025 = torch.from_numpy(x_2025_norm)
    with torch.no_grad():
        for _ in range(10):
            _ = model(t_2025)
        samples_pt_batch = []
        for _ in range(100):
            t0 = time.perf_counter_ns()
            out = model(t_2025)
            _ = torch.sigmoid(out[:, 0])
            t1 = time.perf_counter_ns()
            samples_pt_batch.append((t1 - t0) / n_2025)
    samples_pt_batch.sort()
    pt_batch_med = float(samples_pt_batch[len(samples_pt_batch) // 2])
    pt_batch_p99 = float(samples_pt_batch[(len(samples_pt_batch) * 99) // 100])

    # 4. NumPy single-input
    for i in range(100):
        _ = numpy_forward(x_golden_raw[i % len(x_golden_raw)])
    samples_np = []
    for i in range(5000):
        t0 = time.perf_counter_ns()
        _ = numpy_forward(x_golden_raw[i % len(x_golden_raw)])
        t1 = time.perf_counter_ns()
        samples_np.append(t1 - t0)
    samples_np.sort()
    np_med = float(samples_np[len(samples_np) // 2])
    np_p99 = float(samples_np[(len(samples_np) * 99) // 100])

    import_ms = measure_import_torch_ms()

    rows = [
        ("pytorch_single", "framework", pt_single_med, pt_single_p99, f"CPU no_grad; import_torch={import_ms:.0f}ms"),
        ("pytorch_batched_2025", "framework", pt_batch_med, pt_batch_p99, f"per-input over {n_2025} rows"),
        ("numpy_single", "library", np_med, np_p99, "1-by-1 float32 matmul"),
    ]

    print("\n=== Chart D: Python vs PyTorch on Host (H=32) ===")
    for name, kind, med, p99, notes in rows:
        print(f"  {name:22s}: median={med:9.1f} ns   p99={p99:9.1f} ns   ({notes})")
    print(f"  cold `import torch`   : {import_ms:.0f} ms")

    with RESULTS_CSV.open("a", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        for name, kind, med, p99, notes in rows:
            writer.writerow([commit, "host", "chart_d", name, kind, 32, "python", f"{med:.1f}", f"{p99:.1f}", notes])
    print(f"\nAppended Chart D rows to {RESULTS_CSV}")


if __name__ == "__main__":
    main()
