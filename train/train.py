#!/usr/bin/env python3
"""Train MLP forecasters (hidden 32, 128, 512) and linear baseline on 2018-2024 KNYC data.

Nothing is tuned on 2025: normalization statistics and weights come strictly from 2018-2024.
"""

from __future__ import annotations

import json
import pathlib
import random
import time

import numpy as np
import torch
from torch import nn
from torch.utils.data import DataLoader, TensorDataset

from features import NUM_FEATURES, NUM_OUTPUTS, build_dataset

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
CKPT_DIR = REPO_ROOT / "train" / "checkpoints"

SEED = 42
HIDDEN_SIZES = [32, 128, 512]
EPOCHS = 35
BATCH_SIZE = 512
LR = 1e-3
WEIGHT_DECAY = 1e-4


def set_seed(seed: int) -> None:
    random.seed(seed)
    np.random.seed(seed)
    torch.manual_seed(seed)
    if torch.cuda.is_available():
        torch.cuda.manual_seed_all(seed)


def make_mlp(hidden: int) -> nn.Sequential:
    return nn.Sequential(
        nn.Linear(NUM_FEATURES, hidden),
        nn.ReLU(),
        nn.Linear(hidden, hidden),
        nn.ReLU(),
        nn.Linear(hidden, NUM_OUTPUTS),
    )


def make_linear() -> nn.Sequential:
    return nn.Sequential(nn.Linear(NUM_FEATURES, NUM_OUTPUTS))


def fold_output_scale(model: nn.Sequential, out_mean: np.ndarray, out_std: np.ndarray) -> nn.Sequential:
    """Fold target un-standardization for temp (idx 1) and pressure (idx 2) into the final Linear layer."""
    last: nn.Linear = model[-1]  # type: ignore[assignment]
    with torch.no_grad():
        for idx in (1, 2):
            scale = float(out_std[idx])
            offset = float(out_mean[idx])
            last.weight[idx].mul_(scale)
            last.bias[idx].mul_(scale).add_(offset)
    return model


@torch.no_grad()
def predict_model(model: nn.Module, x_norm: np.ndarray, device: torch.device) -> np.ndarray:
    model.eval()
    xt = torch.from_numpy(x_norm).to(device)
    logits = model(xt).cpu().numpy()
    out = logits.copy()
    out[:, 0] = 1.0 / (1.0 + np.exp(-np.clip(logits[:, 0], -60.0, 60.0)))
    return out


def evaluate_predictions(name: str, preds: np.ndarray, y_true: np.ndarray, pers_metrics: dict | None = None) -> dict:
    rain_true = y_true[:, 0]
    rain_prob = np.clip(preds[:, 0], 0.0, 1.0)
    rain_pred = (rain_prob >= 0.5).astype(np.float32)

    brier = float(np.mean((rain_prob - rain_true) ** 2))
    hits = int(np.sum((rain_pred == 1) & (rain_true == 1)))
    misses = int(np.sum((rain_pred == 0) & (rain_true == 1)))
    false_alarms = int(np.sum((rain_pred == 1) & (rain_true == 0)))

    temp_mae_f = float(np.mean(np.abs(preds[:, 1] - y_true[:, 1])) * 1.8)
    pres_mae_hpa = float(np.mean(np.abs(preds[:, 2] - y_true[:, 2])))

    metrics = {
        "model": name,
        "brier": brier,
        "hits": hits,
        "misses": misses,
        "false_alarms": false_alarms,
        "temp_mae_f": temp_mae_f,
        "pres_mae_hpa": pres_mae_hpa,
    }
    if pers_metrics is not None:
        metrics["rain_skill"] = 1.0 - brier / pers_metrics["brier"]
        metrics["temp_skill"] = 1.0 - temp_mae_f / pers_metrics["temp_mae_f"]
        metrics["pres_skill"] = 1.0 - pres_mae_hpa / pers_metrics["pres_mae_hpa"]
    else:
        metrics["rain_skill"] = 0.0
        metrics["temp_skill"] = 0.0
        metrics["pres_skill"] = 0.0
    return metrics


def train_one(
    name: str,
    model: nn.Sequential,
    x_train: np.ndarray,
    y_train_std: np.ndarray,
    out_mean: np.ndarray,
    out_std: np.ndarray,
    device: torch.device,
) -> nn.Sequential:
    set_seed(SEED)
    model = model.to(device)
    ds = TensorDataset(torch.from_numpy(x_train), torch.from_numpy(y_train_std))
    loader = DataLoader(ds, batch_size=BATCH_SIZE, shuffle=True)

    opt = torch.optim.AdamW(model.parameters(), lr=LR, weight_decay=WEIGHT_DECAY)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=EPOCHS)
    bce = nn.BCEWithLogitsLoss()
    mse = nn.MSELoss()

    t0 = time.perf_counter()
    for _epoch in range(EPOCHS):
        model.train()
        for xb, yb in loader:
            xb = xb.to(device)
            yb = yb.to(device)
            opt.zero_grad()
            pred = model(xb)
            loss = bce(pred[:, 0], yb[:, 0]) + mse(pred[:, 1], yb[:, 1]) + mse(pred[:, 2], yb[:, 2])
            loss.backward()
            opt.step()
        sched.step()

    elapsed = time.perf_counter() - t0
    n_params = sum(p.numel() for p in model.parameters())
    print(f"[train] {name:8s} ({n_params:7,} params) finished {EPOCHS} epochs in {elapsed:.1f}s")

    model = model.cpu()
    fold_output_scale(model, out_mean, out_std)
    return model


def main() -> None:
    CKPT_DIR.mkdir(parents=True, exist_ok=True)
    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    print(f"[train] Using device: {device}")

    ds = build_dataset()
    train_mask = ds.years <= 2024
    test_mask = ds.years == 2025

    x_train_raw, y_train = ds.X[train_mask], ds.Y[train_mask]
    x_test_raw, y_test = ds.X[test_mask], ds.Y[test_mask]
    print(
        f"[train] Split by time: train (2018-2024) = {len(x_train_raw):,}, "
        f"test (2025) = {len(x_test_raw):,} (rain windows in 2025: {int(y_test[:, 0].sum()):,})"
    )

    # Normalization strictly from training years (2018-2024).
    x_mean = x_train_raw.mean(axis=0).astype(np.float32)
    x_std = x_train_raw.std(axis=0).astype(np.float32)
    x_inv_std = (1.0 / np.where(x_std > 1e-6, x_std, 1.0)).astype(np.float32)

    x_train = (x_train_raw - x_mean) * x_inv_std
    x_test = (x_test_raw - x_mean) * x_inv_std

    # Standardize regression targets during training (folded back into final Linear layer after training).
    out_mean = np.array([0.0, y_train[:, 1].mean(), y_train[:, 2].mean()], dtype=np.float32)
    out_std = np.array([1.0, y_train[:, 1].std(), y_train[:, 2].std()], dtype=np.float32)
    y_train_std = y_train.copy()
    y_train_std[:, 1] = (y_train[:, 1] - out_mean[1]) / out_std[1]
    y_train_std[:, 2] = (y_train[:, 2] - out_mean[2]) / out_std[2]

    # Persistence baseline on 2025:
    # - rain probability = training climatology base rate? No: persistence for rain is "rained in last 6h"
    #   or current state; for Brier yardstick we use rain climatology vs persistence. Wait: let's check
    #   "the next 6 h look like now": temp_6h = temp_now, pressure_6h = pressure_now,
    #   and rain_6h = training base rate or last-6h rain. Let's compute exact persistence (last-6h rain = 0/1)
    #   Wait: standard persistence for 6h ahead uses current temp, current pressure, and observed rain in past 6h
    #   (or constant 0.0 / base rate). Let's check past-6h rain vs climatology; using current temp/pressure
    #   and climatological rain base rate from 2018-2024 gives a proper probabilistic Brier yardstick!
    rain_base_rate = float(y_train[:, 0].mean())
    pers_preds = np.column_stack(
        [
            np.full(len(x_test_raw), rain_base_rate, dtype=np.float32),
            x_test_raw[:, 3],  # temp_c now
            x_test_raw[:, 0],  # pressure_hpa now
        ]
    )
    pers_metrics = evaluate_predictions("persistence", pers_preds, y_test)
    all_metrics = [pers_metrics]

    specs: list[tuple[str, nn.Sequential]] = [("linear", make_linear())] + [
        (f"mlp_{h}", make_mlp(h)) for h in HIDDEN_SIZES
    ]

    for name, arch in specs:
        model = train_one(name, arch, x_train, y_train_std, out_mean, out_std, device)
        preds = predict_model(model.to(device), x_test, device)
        metrics = evaluate_predictions(name, preds, y_test, pers_metrics)
        all_metrics.append(metrics)

        torch.save(
            {
                "name": name,
                "state_dict": model.cpu().state_dict(),
                "x_mean": x_mean,
                "x_inv_std": x_inv_std,
                "rain_base_rate": rain_base_rate,
            },
            CKPT_DIR / f"{name}.pt",
        )

    summary_path = CKPT_DIR / "python_accuracy_2025.json"
    summary_path.write_text(json.dumps(all_metrics, indent=2), encoding="utf-8")

    print("\n=== Python 2025 Accuracy Table (train: 2018-2024, test: 2025) ===")
    print(f"2025 rain windows (>= 0.01 in over 6h): {int(y_test[:, 0].sum())} / {len(y_test)} ({100*y_test[:,0].mean():.1f}%)")
    print(
        f"{'Model':12s} | {'Brier':7s} {'R-Skill':8s} | {'Hit':4s} {'Miss':4s} {'FA':4s} | "
        f"{'T-MAE(F)':8s} {'T-Skill':8s} | {'P-MAE':7s} {'P-Skill':8s}"
    )
    print("-" * 92)
    for m in all_metrics:
        print(
            f"{m['model']:12s} | {m['brier']:7.4f} {m['rain_skill']:+7.3f} | "
            f"{m['hits']:4d} {m['misses']:4d} {m['false_alarms']:4d} | "
            f"{m['temp_mae_f']:8.2f} {m['temp_skill']:+7.3f} | "
            f"{m['pres_mae_hpa']:7.2f} {m['pres_skill']:+7.3f}"
        )


if __name__ == "__main__":
    main()
