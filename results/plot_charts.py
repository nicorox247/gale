#!/usr/bin/env python3
"""Generate Charts A-D directly from results/backtest_2025.csv and results/results.csv."""

from __future__ import annotations

import csv
import pathlib

import matplotlib.pyplot as plt
import numpy as np

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
RESULTS_DIR = REPO_ROOT / "results"
BACKTEST_CSV = RESULTS_DIR / "backtest_2025.csv"
RESULTS_CSV = RESULTS_DIR / "results.csv"


def plot_chart_a() -> None:
    if not BACKTEST_CSV.exists():
        print("[plot] Skipping Chart A: backtest_2025.csv not found")
        return

    rows = list(csv.DictReader(BACKTEST_CSV.open("r", encoding="utf-8", newline="")))
    models = [r["model"] for r in rows]
    rain_skill = [float(r["rain_skill"]) * 100.0 for r in rows]
    temp_skill = [float(r["temp_skill"]) * 100.0 if r["temp_skill"] else np.nan for r in rows]
    pres_skill = [float(r["pres_skill"]) * 100.0 if r["pres_skill"] else np.nan for r in rows]
    commit = rows[0]["commit"]

    x = np.arange(len(models))
    width = 0.25

    fig, ax = plt.subplots(figsize=(9, 4.8), dpi=160)
    b1 = ax.bar(x - width, rain_skill, width, label="Rain (Brier skill %)", color="#2563eb")
    b2 = ax.bar(x, [0.0 if np.isnan(v) else v for v in temp_skill], width, label="Temp 6h (MAE skill %)", color="#ea580c")
    b3 = ax.bar(x + width, [0.0 if np.isnan(v) else v for v in pres_skill], width, label="Pressure 6h (MAE skill %)", color="#16a34a")

    ax.axhline(0.0, color="#334155", linewidth=1.0)
    ax.set_ylabel("Skill vs. Persistence (%)  [higher is better]")
    ax.set_title(f"Chart A: 2025 Central Park 6h Forecast Skill (C++ lib/core, commit {commit})")
    ax.set_xticks(x)
    ax.set_xticklabels(["Persistence\n(yardstick)", "Zambretti\n(1915, rain only)", "Linear\n(Dense<12,3>)", "MLP-32\n(12->32->32->3)"])
    ax.legend(frameon=False)
    ax.grid(axis="y", linestyle="--", alpha=0.35)

    for bars, vals in [(b1, rain_skill), (b2, temp_skill), (b3, pres_skill)]:
        for bar, v in zip(bars, vals):
            if np.isnan(v):
                continue
            va = "bottom" if v >= 0 else "top"
            offset = 1.2 if v >= 0 else -1.8
            ax.text(bar.get_x() + bar.get_width() / 2, v + offset, f"{v:+.1f}%", ha="center", va=va, fontsize=8)

    fig.tight_layout()
    out = RESULTS_DIR / "chart_a_accuracy.png"
    fig.savefig(out)
    plt.close(fig)
    print(f"[plot] Saved {out}")


def plot_chart_d() -> None:
    if not RESULTS_CSV.exists():
        print("[plot] Skipping Chart D: results.csv not found")
        return

    rows = list(csv.DictReader(RESULTS_CSV.open("r", encoding="utf-8", newline="")))
    lookup: dict[str, tuple[float, float]] = {}
    commit = rows[0]["commit"] if rows else "dev"
    for r in rows:
        if r["platform"] == "host" and int(r["hidden"]) == 32:
            lookup[r["step"]] = (float(r["median_ns"]), float(r["p99_ns"]))

    order = [
        ("pytorch_single", "PyTorch\n(1-by-1, no_grad)", "#dc2626"),
        ("numpy_single", "NumPy\n(1-by-1 float32)", "#d97706"),
        ("step1_vec_double", "C++ Step 1\n(vector<vector<double>>)", "#64748b"),
        ("step4_dense_constexpr", "C++ Step 4\n(Dense<In,Out> constexpr)", "#2563eb"),
        ("pytorch_batched_2025", "PyTorch Batched\n(8,409 rows / input)", "#7c3aed"),
    ]
    labels, meds, colors = [], [], []
    for key, label, color in order:
        if key in lookup:
            labels.append(label)
            meds.append(lookup[key][0])
            colors.append(color)

    if not labels:
        return

    fig, ax = plt.subplots(figsize=(9, 4.6), dpi=160)
    y = np.arange(len(labels))
    bars = ax.barh(y, meds, color=colors)
    ax.set_xscale("log")
    ax.set_yticks(y)
    ax.set_yticklabels(labels)
    ax.invert_yaxis()
    ax.set_xlabel("Median latency per inference (ns, log scale)  [lower is faster]")
    ax.set_title(f"Chart D: C++ vs. Python on Same Host (MLP-32, commit {commit})")
    ax.grid(axis="x", linestyle="--", alpha=0.35)

    for bar, v in zip(bars, meds):
        ax.text(v * 1.15, bar.get_y() + bar.get_height() / 2, f"{v:,.1f} ns", va="center", fontsize=9)

    ax.set_xlim(right=max(meds) * 4.0)
    fig.tight_layout()
    out = RESULTS_DIR / "chart_d_cpp_vs_python.png"
    fig.savefig(out)
    plt.close(fig)
    print(f"[plot] Saved {out}")


def plot_ladder(platform: str) -> None:
    if not RESULTS_CSV.exists():
        return
    rows = [
        r
        for r in csv.DictReader(RESULTS_CSV.open("r", encoding="utf-8", newline=""))
        if r["platform"] == platform and r["chart"] == "ladder"
    ]
    if not rows:
        return

    commit = rows[0]["commit"]
    steps = [
        ("step1_vec_double", "1: vec<vec<double>>\n[baseline]"),
        ("step2_vec_float", "2: float\n[platform]"),
        ("step3_contiguous_float", "3: contiguous\n[language]"),
        ("step4_dense_constexpr", "4: Dense<In,Out>\n[language]"),
        ("step5_raw_c_loops", "5: raw C loops\n[zero-overhead]"),
        ("step6_iram_sram", "6: IRAM + SRAM\n[platform]"),
        ("step7_int8_dense", "7: int8 Dense<>\n[platform+generic]"),
    ]
    sizes = sorted({int(r["hidden"]) for r in rows})
    data = {(r["step"], int(r["hidden"])): float(r["median_ns"]) for r in rows}
    steps = [(k, lbl) for k, lbl in steps if any((k, h) in data for h in sizes)]

    fig, ax = plt.subplots(figsize=(10.5, 4.8), dpi=160)
    x = np.arange(len(steps))
    w = 0.55 if len(sizes) == 1 else 0.25
    palette = {32: "#2563eb", 128: "#0d9488", 512: "#ea580c"}
    for idx, h in enumerate(sizes):
        vals = [data.get((k, h), np.nan) for k, _ in steps]
        offset = (idx - (len(sizes) - 1) / 2.0) * w
        bars = ax.bar(x + offset, vals, w, label=f"H={h}", color=palette.get(h, "#475569"))
        if len(sizes) == 1:
            base = vals[0]
            for bar, v in zip(bars, vals):
                if np.isnan(v):
                    continue
                label = f"{v / 1000.0:.1f} us\n({base / v:.1f}x)" if v >= 1000.0 else f"{v:.0f} ns"
                ax.text(bar.get_x() + bar.get_width() / 2, v * 1.15, label, ha="center", va="bottom", fontsize=8)

    ax.set_yscale("log")
    if len(sizes) == 1:
        ax.set_ylim(top=max(v for v in [data.get((k, sizes[0]), 0.0) for k, _ in steps]) * 3.5)
    ax.set_ylabel("Median latency (ns, log scale)")
    ax.set_title(f"Chart B ({platform}): Optimization Ladder (commit {commit})")
    ax.set_xticks(x)
    ax.set_xticklabels([lbl for _, lbl in steps], fontsize=8)
    ax.legend(frameon=False)
    ax.grid(axis="y", linestyle="--", alpha=0.35)
    fig.tight_layout()
    out = RESULTS_DIR / f"chart_b_ladder_{platform}.png"
    fig.savefig(out)
    plt.close(fig)
    print(f"[plot] Saved {out}")


def plot_chart_c(platform: str) -> None:
    if not RESULTS_CSV.exists():
        return
    rows = [
        r
        for r in csv.DictReader(RESULTS_CSV.open("r", encoding="utf-8", newline=""))
        if r["platform"] == platform and r["chart"] == "interface"
    ]
    if not rows:
        return

    commit = rows[0]["commit"]
    steps = [
        ("virtual_base", "Virtual base\nclass"),
        ("crtp", "CRTP"),
        ("concept", "C++20\nconcept"),
    ]
    data = {r["step"]: float(r["median_ns"]) for r in rows}
    labels = [lbl for k, lbl in steps if k in data]
    vals = [data[k] for k, lbl in steps if k in data]
    if not vals:
        return

    fig, ax = plt.subplots(figsize=(6.5, 4.4), dpi=160)
    x = np.arange(len(labels))
    bars = ax.bar(x, vals, 0.5, color="#2563eb")
    ax.set_ylabel("Median latency (ns)")
    ax.set_title(f"Chart C ({platform}): Interface Dispatch Cost (commit {commit})")
    ax.set_xticks(x)
    ax.set_xticklabels(labels)
    ax.grid(axis="y", linestyle="--", alpha=0.35)
    top = max(vals)
    ax.set_ylim(top=top * 1.35 if top > 0 else 1.0)
    for bar, v in zip(bars, vals):
        ax.text(bar.get_x() + bar.get_width() / 2, v + top * 0.03, f"{v:.0f} ns", ha="center", va="bottom", fontsize=9)
    spread = (max(vals) - min(vals)) / max(vals) * 100.0 if max(vals) > 0 else 0.0
    fig.text(
        0.5,
        0.005,
        f"Spread across dispatch styles: {spread:.1f}% — the compiler erases the abstraction cost either way.",
        ha="center",
        va="bottom",
        fontsize=8,
        color="#475569",
    )
    fig.tight_layout(rect=(0.0, 0.05, 1.0, 1.0))
    out = RESULTS_DIR / f"chart_c_interface_{platform}.png"
    fig.savefig(out)
    plt.close(fig)
    print(f"[plot] Saved {out}")


def main() -> None:
    plot_chart_a()
    plot_chart_d()
    plot_ladder("host")
    plot_ladder("esp32s3")
    plot_chart_c("host")
    plot_chart_c("esp32s3")


if __name__ == "__main__":
    main()
