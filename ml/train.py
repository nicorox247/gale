"""Trains the neural-network weather forecaster: a tiny MLP that predicts
conditions `FORECAST_HOURS_AHEAD` hours out, as a softmax over classes --
Zambretti's counterpart, but learned instead of a hand-coded table.

Two label modes, picked with --label-mode (default sky4):
  sky4         4 classes: clear/cloudy/rain/storm.
  rain-binary  2 classes: no_rain/rain. The much easier rain-vs-not question
               (no clear/cloudy ambiguity, no near-unlearnable storm class at
               0.4% of hours). Re-run with --label-mode rain-binary to
               regenerate nn_weights.hpp this way; lib/core/src/wx/
               nn_forecast.hpp reads kClassCount from the header, so nothing
               on the firmware side needs to change.

--class-weight controls how hard the loss tries to catch rare classes
(storm, or rain in binary mode) at the cost of raw accuracy: "inverse" is
most aggressive and can push accuracy below the majority-class baseline;
"sqrt-inverse" (default) is a middle ground that still beats the baseline
while keeping real recall on rain/storm; "none" chases raw accuracy only and
mostly just learns to predict the commonest class. Evaluated after training
against: the majority-class baseline, and a per-class precision/recall/
confusion breakdown -- see evaluate().

Trains on Manhattan's public historical weather record, not the board's own
logs: the relationship (pressure/temperature/humidity trends -> what the sky
does next) is physical, not specific to our BME680, and the public record
covers years where our board has only run for weeks. Accuracy against the
board's own live readings is tracked later, server-side, once the model is
deployed (see TODO.md).

    pip install -r ml/requirements.txt
    python ml/train.py

Caches the fetched weather history to ml/data/ (re-running skips the fetch
unless --refresh-data is passed) and writes the trained weights as plain
float tables to lib/core/src/wx/nn_weights.hpp. The on-chip inference code
(lib/core/src/wx/nn_forecast.hpp) must build features the exact same way as
`build_features` below, or the model sees different inputs at inference than
it was trained on.
"""

from __future__ import annotations

import argparse
import datetime as dt
from pathlib import Path

import numpy as np
import pandas as pd
import requests
import torch
from torch import nn

REPO_ROOT = Path(__file__).resolve().parent.parent
DATA_CACHE = Path(__file__).resolve().parent / "data" / "open_meteo_manhattan.csv"
WEIGHTS_HEADER = REPO_ROOT / "lib" / "core" / "src" / "wx" / "nn_weights.hpp"

# Central Park, Manhattan.
LATITUDE = 40.7831
LONGITUDE = -73.9712

HOURLY_VARS = ["temperature_2m", "relative_humidity_2m", "pressure_msl", "weathercode"]

SKY4_CLASS_NAMES = ["clear", "cloudy", "rain", "storm"]
RAIN_BINARY_CLASS_NAMES = ["no_rain", "rain"]
LABEL_MODE_CLASS_NAMES = {"sky4": SKY4_CLASS_NAMES, "rain-binary": RAIN_BINARY_CLASS_NAMES}

# WMO weather codes (Open-Meteo's `weathercode`) bucketed into the 4 sky4
# classes. "rain" also covers ordinary snow/sleet; "storm" is thunder, or
# showers heavy/violent enough to be their own code. rain-binary mode
# collapses classes 2 and 3 (rain, storm) into a single "rain" label.
WMO_TO_SKY4_CLASS = {
    0: 0, 1: 0,                         # clear, mainly clear
    2: 1, 3: 1, 45: 1, 48: 1,           # partly cloudy, overcast, fog
    51: 2, 53: 2, 55: 2, 56: 2, 57: 2,  # drizzle
    61: 2, 63: 2, 66: 2, 67: 2,         # rain, freezing rain
    71: 2, 73: 2, 77: 2,                # snow, snow grains
    80: 2, 81: 2,                       # rain showers
    85: 2,                              # snow showers
    65: 3, 75: 3, 82: 3, 86: 3,         # heavy/violent rain or snow showers
    95: 3, 96: 3, 99: 3,                # thunderstorm
}
SKY4_TO_RAIN_BINARY = {0: 0, 1: 0, 2: 1, 3: 1}

FORECAST_HOURS_AHEAD = 3  # matches Zambretti's own 3 h trend window

# Order here is the order the exported weight matrices expect, and the order
# lib/core/src/wx/nn_forecast.hpp's build_features() must produce.
FEATURE_COLUMNS = [
    "pressure",
    "pressure_delta_1h",
    "pressure_delta_2h",
    "pressure_delta_3h",
    "zambretti_rank",
    "temperature",
    "humidity",
    "humidity_delta_3h",
    "month_sin",
    "month_cos",
    "hour_sin",
    "hour_cos",
]

# A vectorized port of wx::zambretti (lib/core/src/wx/zambretti.hpp) -- same
# tables, same thresholds, same summer shift. Ported rather than imported
# since this runs on 20 years of hourly rows (numpy ops throughout, no
# per-row Python loop, so it stays one vectorized pass over the whole
# dataset -- an explicit Python-side sliding window would just be slower).
# Zambretti's own forecast is used here as an input feature, not just a
# baseline to compare against: the NN gets to build on it rather than
# re-derive it from scratch, and in testing this measurably helped recall
# without the model collapsing into just repeating Zambretti's call (see the
# "spread of predicted probability within a fixed Zambretti rank" check in
# evaluate()).
ZAMBRETTI_TREND_THRESHOLD_HPA = 1.6
ZAMBRETTI_BOTTOM_HPA = 950.0
ZAMBRETTI_TOP_HPA = 1050.0
ZAMBRETTI_RANGE_HPA = ZAMBRETTI_TOP_HPA - ZAMBRETTI_BOTTOM_HPA
ZAMBRETTI_STEP_HPA = ZAMBRETTI_RANGE_HPA / 22.0
ZAMBRETTI_SUMMER_SHIFT_HPA = 0.07 * ZAMBRETTI_RANGE_HPA
ZAMBRETTI_SUMMER_MONTHS = {4, 5, 6, 7, 8, 9}

# Index = step on the 950-1050 hPa scale; value = forecast rank (0 = 'A' .. 25 = 'Z').
ZAMBRETTI_RISING = np.array([25, 25, 25, 24, 24, 19, 16, 12, 11, 9, 8, 6, 5, 2, 1, 1, 0, 0, 0, 0, 0, 0])
ZAMBRETTI_STEADY = np.array([25, 25, 25, 25, 25, 25, 23, 23, 22, 18, 15, 13, 10, 4, 1, 1, 0, 0, 0, 0, 0, 0])
ZAMBRETTI_FALLING = np.array([25, 25, 25, 25, 25, 25, 25, 25, 23, 23, 21, 20, 17, 14, 7, 3, 1, 1, 1, 0, 0, 0])
ZAMBRETTI_TABLES_BY_TREND = np.stack([ZAMBRETTI_FALLING, ZAMBRETTI_STEADY, ZAMBRETTI_RISING])  # trend index: -1,0,1 -> 0,1,2


def zambretti_rank(pressure_msl: pd.Series, pressure_delta_3h: pd.Series, month: np.ndarray) -> np.ndarray:
    """Zambretti's forecast, as a 0-25 rank ('A'=0 settled fine .. 'Z'=25
    stormy), vectorized over every row at once."""
    trend = np.where(pressure_delta_3h > ZAMBRETTI_TREND_THRESHOLD_HPA, 1,
                      np.where(pressure_delta_3h < -ZAMBRETTI_TREND_THRESHOLD_HPA, -1, 0))
    summer = np.isin(month, list(ZAMBRETTI_SUMMER_MONTHS))
    p = pressure_msl.to_numpy(dtype=np.float64).copy()
    p = np.where(summer & (trend == 1), p + ZAMBRETTI_SUMMER_SHIFT_HPA, p)
    p = np.where(summer & (trend == -1), p - ZAMBRETTI_SUMMER_SHIFT_HPA, p)

    steps = (p - ZAMBRETTI_BOTTOM_HPA) / ZAMBRETTI_STEP_HPA
    option = np.clip(np.floor(steps), 0, 21).astype(np.int64)
    table_index = trend + 1  # falling=-1 -> 0, steady=0 -> 1, rising=1 -> 2
    return ZAMBRETTI_TABLES_BY_TREND[table_index, option].astype(np.float32)


HIDDEN1 = 16
HIDDEN2 = 8


def fetch_weather_history(start: dt.date, end: dt.date) -> pd.DataFrame:
    """Hourly Manhattan weather from Open-Meteo's historical archive, one
    request per calendar year (the archive has no documented range limit,
    but smaller requests are easier to retry and debug)."""
    frames = []
    year = start.year
    while year <= end.year:
        chunk_start = max(start, dt.date(year, 1, 1))
        chunk_end = min(end, dt.date(year, 12, 31))
        resp = requests.get(
            "https://archive-api.open-meteo.com/v1/archive",
            params={
                "latitude": LATITUDE,
                "longitude": LONGITUDE,
                "start_date": chunk_start.isoformat(),
                "end_date": chunk_end.isoformat(),
                "hourly": ",".join(HOURLY_VARS),
                # UTC, not Eastern: the board has no timezone/DST logic (see
                # wx::month_from_unix in zambretti.hpp, which already takes
                # the same shortcut for month), so month/hour features here
                # must use the same breakdown the chip can actually produce
                # from a bare unix_s, or training sees a different hour than
                # inference ever will.
                "timezone": "UTC",
            },
            timeout=30,
        )
        resp.raise_for_status()
        hourly = resp.json()["hourly"]
        frames.append(pd.DataFrame(hourly))
        year += 1
    df = pd.concat(frames, ignore_index=True)
    df["time"] = pd.to_datetime(df["time"])
    return df.set_index("time").sort_index()


def load_weather_history(start: dt.date, end: dt.date, refresh: bool) -> pd.DataFrame:
    if not refresh and DATA_CACHE.exists():
        df = pd.read_csv(DATA_CACHE, index_col="time", parse_dates=["time"])
        if df.index.min().date() <= start and df.index.max().date() >= end:
            return df
    df = fetch_weather_history(start, end)
    DATA_CACHE.parent.mkdir(parents=True, exist_ok=True)
    df.to_csv(DATA_CACHE)
    return df


def build_features(df: pd.DataFrame) -> pd.DataFrame:
    """Engineered features, built the same way lib/core/src/wx/nn_forecast.hpp
    must build them on-chip from the BME680's history ring buffer. Open-Meteo's
    `pressure_msl` is already sea-level pressure (unlike the board's raw
    station reading, which needs wx::to_sea_level + the board's altitude), so
    nothing else here is device-specific."""
    out = pd.DataFrame(index=df.index)
    out["pressure"] = df["pressure_msl"]
    out["pressure_delta_1h"] = df["pressure_msl"].diff(1)
    out["pressure_delta_2h"] = df["pressure_msl"].diff(2)
    out["pressure_delta_3h"] = df["pressure_msl"].diff(3)
    out["zambretti_rank"] = zambretti_rank(df["pressure_msl"], out["pressure_delta_3h"], df.index.month.to_numpy())
    out["temperature"] = df["temperature_2m"]
    out["humidity"] = df["relative_humidity_2m"]
    out["humidity_delta_3h"] = df["relative_humidity_2m"].diff(3)
    month_angle = 2.0 * np.pi * df.index.month / 12.0
    hour_angle = 2.0 * np.pi * df.index.hour / 24.0
    out["month_sin"] = np.sin(month_angle)
    out["month_cos"] = np.cos(month_angle)
    out["hour_sin"] = np.sin(hour_angle)
    out["hour_cos"] = np.cos(hour_angle)
    assert list(out.columns) == FEATURE_COLUMNS
    return out


def build_labels(df: pd.DataFrame, label_mode: str) -> pd.Series:
    sky4_class = df["weathercode"].map(WMO_TO_SKY4_CLASS)
    if sky4_class.isna().any():
        unknown = sorted(df.loc[sky4_class.isna(), "weathercode"].unique())
        raise ValueError(f"unmapped WMO weather codes: {unknown}")
    if label_mode == "rain-binary":
        sky4_class = sky4_class.map(SKY4_TO_RAIN_BINARY)
    return sky4_class.shift(-FORECAST_HOURS_AHEAD)


def make_dataset(df: pd.DataFrame, label_mode: str) -> tuple[pd.DataFrame, pd.Series]:
    features = build_features(df)
    labels = build_labels(df, label_mode)
    valid = features.notna().all(axis=1) & labels.notna()
    return features.loc[valid], labels.loc[valid].astype(np.int64)


class TinyMLP(nn.Module):
    def __init__(self, n_features: int, n_classes: int) -> None:
        super().__init__()
        self.fc1 = nn.Linear(n_features, HIDDEN1)
        self.fc2 = nn.Linear(HIDDEN1, HIDDEN2)
        self.fc3 = nn.Linear(HIDDEN2, n_classes)

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        x = torch.relu(self.fc1(x))
        x = torch.relu(self.fc2(x))
        return self.fc3(x)  # logits; softmax happens in the loss / at inference


def time_based_split(features: pd.DataFrame, labels: pd.Series, val_fraction: float):
    split_at = int(len(features) * (1.0 - val_fraction))
    return (
        features.iloc[:split_at], labels.iloc[:split_at],
        features.iloc[split_at:], labels.iloc[split_at:],
    )


def class_weights_for(train_y: np.ndarray, n_classes: int, mode: str) -> torch.Tensor:
    """How much the loss favors rare classes. "inverse" (most aggressive) can
    wreck accuracy on the common classes to chase ones with a handful of
    examples (see storm, at 0.4% of hours); "sqrt-inverse" softens that;
    "none" just optimizes raw accuracy, which rewards always guessing the
    commonest class."""
    counts = np.bincount(train_y, minlength=n_classes).astype(np.float32)
    if mode == "none":
        return torch.ones(n_classes)
    if mode == "sqrt-inverse":
        return torch.tensor(np.sqrt(counts.sum() / np.maximum(counts, 1.0)))
    assert mode == "inverse"
    return torch.tensor(counts.sum() / np.maximum(counts, 1.0))


def train_model(
    train_x: np.ndarray, train_y: np.ndarray, val_x: np.ndarray, val_y: np.ndarray,
    n_classes: int, epochs: int, seed: int, class_weight_mode: str, ordinal_weight: float,
) -> TinyMLP:
    torch.manual_seed(seed)
    model = TinyMLP(n_features=train_x.shape[1], n_classes=n_classes)

    # Clear/cloudy hours vastly outnumber storm hours (or, in rain-binary
    # mode, no_rain vastly outnumbers rain); weight the loss by class
    # frequency (see class_weights_for) so the model doesn't just learn to
    # always predict the majority class.
    class_weight = class_weights_for(train_y, n_classes, class_weight_mode)
    loss_fn = nn.CrossEntropyLoss(weight=class_weight)

    # The classes have a real order (clear < cloudy < rain < storm, same as
    # Zambretti's A-Z is a severity scale, not an arbitrary label set), so
    # "predicted storm, actual clear" is a much worse mistake than
    # "predicted rain, actual storm" -- plain cross-entropy treats both as
    # equally wrong. This adds the predicted distribution's expected squared
    # rank distance from the true class, which plain cross-entropy ignores.
    class_rank = torch.arange(n_classes, dtype=torch.float32)

    def ordinal_penalty(logits: torch.Tensor, targets: torch.Tensor) -> torch.Tensor:
        if ordinal_weight == 0.0:
            return torch.tensor(0.0)
        probabilities = torch.softmax(logits, dim=1)
        rank_distance_sq = (class_rank.unsqueeze(0) - class_rank[targets].unsqueeze(1)) ** 2
        return (probabilities * rank_distance_sq).sum(dim=1).mean()

    optimizer = torch.optim.Adam(model.parameters(), lr=1e-3)
    train_x_t = torch.tensor(train_x, dtype=torch.float32)
    train_y_t = torch.tensor(train_y, dtype=torch.int64)
    val_x_t = torch.tensor(val_x, dtype=torch.float32)
    val_y_t = torch.tensor(val_y, dtype=torch.int64)

    best_val_loss = float("inf")
    best_state = None
    for epoch in range(1, epochs + 1):
        model.train()
        optimizer.zero_grad()
        logits = model(train_x_t)
        loss = loss_fn(logits, train_y_t) + ordinal_weight * ordinal_penalty(logits, train_y_t)
        loss.backward()
        optimizer.step()

        model.eval()
        with torch.no_grad():
            val_logits = model(val_x_t)
            val_loss = (loss_fn(val_logits, val_y_t) + ordinal_weight * ordinal_penalty(val_logits, val_y_t)).item()
            val_acc = (val_logits.argmax(dim=1) == val_y_t).float().mean().item()

        if val_loss < best_val_loss:
            best_val_loss = val_loss
            best_state = {k: v.clone() for k, v in model.state_dict().items()}

        if epoch % 20 == 0 or epoch == epochs:
            train_acc = (logits.argmax(dim=1) == train_y_t).float().mean().item()
            print(f"epoch {epoch:4d}  train loss {loss.item():.4f} acc {train_acc:.3f}  "
                  f"val loss {val_loss:.4f} acc {val_acc:.3f}")

    assert best_state is not None
    model.load_state_dict(best_state)
    return model


def evaluate(
    model: TinyMLP, train_y: np.ndarray, val_x: np.ndarray, val_y: np.ndarray, class_names: list[str],
    val_zambretti_rank: np.ndarray | None = None,
) -> None:
    """Prints accuracy against the majority-class baseline (always predict
    the commonest training label) and a per-class precision/recall/confusion
    breakdown -- top-line accuracy alone hides whether a model is actually
    any good at the classes that matter (e.g. rain, storm) or just coasting
    on the common ones (clear, cloudy). For a 2-class model, also prints a
    calibration table and Brier score (the model is supposed to produce a
    genuine probability, not just a label, so "is it calibrated" is its own
    question, separate from accuracy). If val_zambretti_rank is given (i.e.
    Zambretti's own forecast is one of the input features), also checks
    whether the model still uses the rest of the feature vector, or just
    learned to repeat Zambretti's call.
    """
    n_classes = len(class_names)
    with torch.no_grad():
        probabilities = torch.softmax(model(torch.tensor(val_x, dtype=torch.float32)), dim=1).numpy()
    predicted = probabilities.argmax(axis=1)

    majority_class = np.bincount(train_y, minlength=n_classes).argmax()
    majority_baseline_acc = float((val_y == majority_class).mean())
    model_acc = float((predicted == val_y).mean())
    print(f"  validation accuracy: {model_acc:.3f}  (majority-class baseline, always "
          f"'{class_names[majority_class]}': {majority_baseline_acc:.3f})")

    confusion = np.zeros((n_classes, n_classes), dtype=np.int64)  # rows = actual, cols = predicted
    for actual, predicted_class in zip(val_y, predicted):
        confusion[actual, predicted_class] += 1

    print(f"  {'':10s}" + "".join(f"{name:>10s}" for name in class_names) + "   recall")
    for i, name in enumerate(class_names):
        row = confusion[i]
        recall = row[i] / row.sum() if row.sum() > 0 else float("nan")
        print(f"  actual {name:10s}" + "".join(f"{v:10d}" for v in row) + f"   {recall:.3f}")
    print(f"  {'precision':10s}" + "".join(
        f"{(confusion[i, i] / confusion[:, i].sum() if confusion[:, i].sum() > 0 else float('nan')):10.3f}"
        for i in range(n_classes)))

    if n_classes == 2:
        p_rain = probabilities[:, 1]
        brier = float(np.mean((p_rain - val_y) ** 2))
        print(f"  Brier score (lower = better calibrated; 0.25 = always guessing 50%): {brier:.4f}")
        bin_edges = np.linspace(0.0, 1.0, 11)
        bin_index = np.clip(np.digitize(p_rain, bin_edges[1:-1]), 0, 9)
        print(f"  calibration ('{class_names[1]}'): predicted probability vs. actual frequency, by bin")
        for b in range(10):
            mask = bin_index == b
            if mask.sum() == 0:
                continue
            print(f"    [{bin_edges[b]:.1f}, {bin_edges[b + 1]:.1f})  n={mask.sum():6d}  "
                  f"predicted avg {p_rain[mask].mean():.3f}  actual freq {val_y[mask].mean():.3f}")

    if val_zambretti_rank is not None:
        # Does the model still use the rest of the feature vector, or did it
        # just learn to repeat Zambretti's call? Group predicted P(rain) by
        # Zambretti's own rank and look at the spread within each group: near
        # 0 means the net's answer is (almost) a pure function of Zambretti's
        # rank alone; a real spread means the other features still move the
        # prediction for a fixed Zambretti call.
        p_rain = probabilities[:, 1] if n_classes == 2 else probabilities.max(axis=1)
        spreads = [p_rain[val_zambretti_rank == r].std()
                   for r in np.unique(val_zambretti_rank) if (val_zambretti_rank == r).sum() > 1]
        if spreads:
            print(f"  spread of predicted probability within a fixed Zambretti rank: "
                  f"mean std {np.mean(spreads):.3f} (near 0 = model just repeats Zambretti's call)")


def format_float_array(values: np.ndarray) -> str:
    return ", ".join(f"{v:.8g}f" for v in values.flatten())


def write_weights_header(
    model: TinyMLP, feature_mean: np.ndarray, feature_std: np.ndarray, class_names: list[str],
) -> None:
    fc1_w = model.fc1.weight.detach().numpy()  # (HIDDEN1, n_features)
    fc1_b = model.fc1.bias.detach().numpy()
    fc2_w = model.fc2.weight.detach().numpy()  # (HIDDEN2, HIDDEN1)
    fc2_b = model.fc2.bias.detach().numpy()
    fc3_w = model.fc3.weight.detach().numpy()  # (n_classes, HIDDEN2)
    fc3_b = model.fc3.bias.detach().numpy()

    n_features = len(FEATURE_COLUMNS)
    n_classes = len(class_names)
    class_names_cpp = ", ".join(f'"{name}"' for name in class_names)

    header = f"""// Generated by ml/train.py. Do not hand-edit -- re-run the script instead.
//
// A 3-layer MLP (softmax over {n_classes} classes, {FORECAST_HOURS_AHEAD} h ahead) trained
// on Manhattan's public historical weather record. See lib/core/src/wx/nn_forecast.hpp
// for the forward pass and lib/core/src/wx/nn_forecast.hpp's build_features() for the
// feature order these tables assume.
#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace wx::nn_weights {{

inline constexpr std::size_t kFeatureCount = {n_features};
inline constexpr std::size_t kHidden1 = {HIDDEN1};
inline constexpr std::size_t kHidden2 = {HIDDEN2};
inline constexpr std::size_t kClassCount = {n_classes};

inline constexpr std::array<std::string_view, kClassCount> kClassNames{{{class_names_cpp}}};

// Standardization applied to raw features before the first layer: (x - mean) / std.
inline constexpr std::array<float, kFeatureCount> kFeatureMean{{{format_float_array(feature_mean)}}};
inline constexpr std::array<float, kFeatureCount> kFeatureStd{{{format_float_array(feature_std)}}};

// Row-major: kW1[i * kFeatureCount + j] is the weight from input j to hidden-1 unit i.
inline constexpr std::array<float, kHidden1 * kFeatureCount> kW1{{{format_float_array(fc1_w)}}};
inline constexpr std::array<float, kHidden1> kB1{{{format_float_array(fc1_b)}}};

inline constexpr std::array<float, kHidden2 * kHidden1> kW2{{{format_float_array(fc2_w)}}};
inline constexpr std::array<float, kHidden2> kB2{{{format_float_array(fc2_b)}}};

inline constexpr std::array<float, kClassCount * kHidden2> kW3{{{format_float_array(fc3_w)}}};
inline constexpr std::array<float, kClassCount> kB3{{{format_float_array(fc3_b)}}};

}}  // namespace wx::nn_weights
"""
    WEIGHTS_HEADER.parent.mkdir(parents=True, exist_ok=True)
    WEIGHTS_HEADER.write_text(header)
    print(f"wrote {WEIGHTS_HEADER.relative_to(REPO_ROOT)}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--years", type=int, default=20, help="years of history to train on")
    parser.add_argument("--val-fraction", type=float, default=0.15)
    parser.add_argument("--epochs", type=int, default=400)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--refresh-data", action="store_true", help="re-fetch from Open-Meteo even if cached")
    parser.add_argument("--label-mode", choices=list(LABEL_MODE_CLASS_NAMES), default="sky4")
    parser.add_argument("--class-weight", choices=["inverse", "sqrt-inverse", "none"], default="sqrt-inverse")
    parser.add_argument("--ordinal-weight", type=float, default=0.0,
                         help="penalize predictions by squared rank distance from the true class "
                              "(sky4 only: clear < cloudy < rain < storm); 0 disables it")
    args = parser.parse_args()
    class_names = LABEL_MODE_CLASS_NAMES[args.label_mode]

    end = dt.date.today() - dt.timedelta(days=2)  # the archive lags a day or two behind today
    start = dt.date(end.year - args.years, end.month, end.day)

    print(f"loading Manhattan weather history {start} .. {end}")
    raw = load_weather_history(start, end, args.refresh_data)
    features, labels = make_dataset(raw, args.label_mode)
    print(f"{len(features)} usable hourly rows after lag/label windows")
    print("class balance:", {class_names[c]: int((labels == c).sum()) for c in range(len(class_names))})

    train_f, train_l, val_f, val_l = time_based_split(features, labels, args.val_fraction)

    feature_mean = train_f.mean(axis=0).to_numpy(dtype=np.float32)
    feature_std = train_f.std(axis=0).replace(0, 1.0).to_numpy(dtype=np.float32)

    train_x = ((train_f - feature_mean) / feature_std).to_numpy(dtype=np.float32)
    val_x = ((val_f - feature_mean) / feature_std).to_numpy(dtype=np.float32)

    model = train_model(train_x, train_l.to_numpy(), val_x, val_l.to_numpy(),
                         len(class_names), args.epochs, args.seed, args.class_weight, args.ordinal_weight)
    val_zambretti_rank = val_f["zambretti_rank"].to_numpy() if "zambretti_rank" in val_f.columns else None
    evaluate(model, train_l.to_numpy(), val_x, val_l.to_numpy(), class_names, val_zambretti_rank)
    write_weights_header(model, feature_mean, feature_std, class_names)


if __name__ == "__main__":
    main()
