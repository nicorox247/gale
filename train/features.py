"""Shared KNYC ASOS parsing, feature computation, and dataset construction.

Every formula in `compute_features` uses float32 arithmetic and mirrors
`lib/core/src/wx/features.hpp` so Python and C++ agree to < 1e-5.
"""

from __future__ import annotations

import csv
import datetime as dt
import math
import pathlib
from dataclasses import dataclass

import numpy as np

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
RAW_CSV = REPO_ROOT / "data" / "knyc_raw.csv"

INHG_TO_HPA = 33.8638866667
RAIN_THRESHOLD_IN = 0.01

# Physical sanity bounds (matches wx::units.hpp / real-world NYC weather).
MIN_PRESSURE_HPA = 870.0
MAX_PRESSURE_HPA = 1085.0
MIN_TEMP_C = -40.0
MAX_TEMP_C = 60.0
MIN_RH_PCT = 1.0
MAX_RH_PCT = 100.0

FEATURE_NAMES = [
    "pressure_hpa",
    "dp_3h_hpa",
    "dp_6h_hpa",
    "temp_c",
    "rh_pct",
    "dewpoint_dep_c",
    "dt_3h_c",
    "drh_3h_pct",
    "sin_hour",
    "cos_hour",
    "sin_doy",
    "cos_doy",
]
NUM_FEATURES = len(FEATURE_NAMES)
NUM_OUTPUTS = 3


@dataclass(frozen=True)
class HourlyObs:
    hour_index: int  # floor(unix_s / 3600)
    unix_s: int
    year: int
    pressure_hpa: float
    temp_c: float
    rh_pct: float
    p01i: float


@dataclass
class Dataset:
    raw: np.ndarray       # shape (N, 8): [unix_s, p, p3, p6, t, t3, rh, rh3] as float64
    X: np.ndarray         # shape (N, 12) float32
    Y: np.ndarray         # shape (N, 3)  float32: [rain_01, temp_6h_c, pressure_6h_hpa]
    years: np.ndarray     # shape (N,)    int32


def dewpoint_c_f32(temp_c: float, rh_pct: float) -> float:
    """Magnus-Tetens dewpoint (Alduchov & Eskridge 1996) in float32."""
    t = np.float32(temp_c)
    rh = np.float32(max(min(rh_pct, 100.0), 1.0))
    gamma = np.float32(math.log(float(rh) / 100.0)) + np.float32(17.625) * t / (np.float32(243.04) + t)
    return float((np.float32(243.04) * gamma) / (np.float32(17.625) - gamma))


def compute_features(
    pressure_hpa: float,
    pressure_3h_hpa: float,
    pressure_6h_hpa: float,
    temp_c: float,
    temp_3h_c: float,
    rh_pct: float,
    rh_3h_pct: float,
    unix_s: int,
) -> np.ndarray:
    """Compute the 12-element float32 feature vector from raw sensor-equivalent inputs."""
    p = np.float32(pressure_hpa)
    p3 = np.float32(pressure_3h_hpa)
    p6 = np.float32(pressure_6h_hpa)
    t = np.float32(temp_c)
    t3 = np.float32(temp_3h_c)
    rh = np.float32(rh_pct)
    rh3 = np.float32(rh_3h_pct)

    dp_3h = p - p3
    dp_6h = p - p6
    dew_dep = t - np.float32(dewpoint_c_f32(float(t), float(rh)))
    dt_3h = t - t3
    drh_3h = rh - rh3

    # Time features derived directly from UTC Unix timestamp (matches C++ chrono / gmtime).
    utc = dt.datetime.fromtimestamp(int(unix_s), tz=dt.timezone.utc)
    hour_frac = np.float32(utc.hour + utc.minute / 60.0)
    doy = np.float32(utc.timetuple().tm_yday - 1)  # 0..365
    two_pi = np.float32(2.0 * math.pi)
    hour_angle = two_pi * hour_frac / np.float32(24.0)
    doy_angle = two_pi * doy / np.float32(365.25)

    return np.array(
        [
            p,
            dp_3h,
            dp_6h,
            t,
            rh,
            dew_dep,
            dt_3h,
            drh_3h,
            np.float32(math.sin(float(hour_angle))),
            np.float32(math.cos(float(hour_angle))),
            np.float32(math.sin(float(doy_angle))),
            np.float32(math.cos(float(doy_angle))),
        ],
        dtype=np.float32,
    )


def _parse_float(val: str) -> float | None:
    s = val.strip()
    if s in ("", "M"):
        return None
    if s == "T":
        return 0.0
    return float(s)


def load_hourly_grid(csv_path: pathlib.Path = RAW_CSV) -> dict[int, HourlyObs]:
    """Load KNYC ASOS CSV into an hour-indexed dictionary, dropping invalid/corrupt rows."""
    grid: dict[int, HourlyObs] = {}
    dropped_bounds = 0

    with csv_path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            tmpc = _parse_float(row["tmpc"])
            relh = _parse_float(row["relh"])
            alti = _parse_float(row["alti"])
            p01i = _parse_float(row["p01i"])
            if tmpc is None or relh is None or alti is None or p01i is None:
                continue

            pressure_hpa = alti * INHG_TO_HPA
            if not (
                MIN_PRESSURE_HPA <= pressure_hpa <= MAX_PRESSURE_HPA
                and MIN_TEMP_C <= tmpc <= MAX_TEMP_C
                and MIN_RH_PCT <= relh <= MAX_RH_PCT
                and p01i >= 0.0
            ):
                dropped_bounds += 1
                continue

            ts = dt.datetime.strptime(row["valid"].strip(), "%Y-%m-%d %H:%M").replace(tzinfo=dt.timezone.utc)
            unix_s = int(ts.timestamp())
            hour_idx = unix_s // 3600
            grid[hour_idx] = HourlyObs(
                hour_index=hour_idx,
                unix_s=unix_s,
                year=ts.year,
                pressure_hpa=pressure_hpa,
                temp_c=tmpc,
                rh_pct=relh,
                p01i=p01i,
            )

    print(f"[features] Loaded {len(grid):,} valid hourly slots (dropped {dropped_bounds} out-of-bounds rows)")
    return grid


def build_dataset(csv_path: pathlib.Path = RAW_CSV) -> Dataset:
    """Build aligned (raw, X, Y, years) samples requiring full t-6h, t-3h, t, and t+1..6h windows."""
    grid = load_hourly_grid(csv_path)
    hours = sorted(grid.keys())

    raw_list: list[list[float]] = []
    x_list: list[np.ndarray] = []
    y_list: list[list[float]] = []
    year_list: list[int] = []

    for h in hours:
        if (h - 6) not in grid or (h - 3) not in grid:
            continue
        if not all((h + k) in grid for k in range(1, 7)):
            continue

        obs = grid[h]
        obs_3h = grid[h - 3]
        obs_6h = grid[h - 6]
        obs_fut = grid[h + 6]

        precip_6h = sum(grid[h + k].p01i for k in range(1, 7))
        rain_label = 1.0 if precip_6h >= RAIN_THRESHOLD_IN else 0.0

        feats = compute_features(
            pressure_hpa=obs.pressure_hpa,
            pressure_3h_hpa=obs_3h.pressure_hpa,
            pressure_6h_hpa=obs_6h.pressure_hpa,
            temp_c=obs.temp_c,
            temp_3h_c=obs_3h.temp_c,
            rh_pct=obs.rh_pct,
            rh_3h_pct=obs_3h.rh_pct,
            unix_s=obs.unix_s,
        )

        raw_list.append(
            [
                float(obs.unix_s),
                obs.pressure_hpa,
                obs_3h.pressure_hpa,
                obs_6h.pressure_hpa,
                obs.temp_c,
                obs_3h.temp_c,
                obs.rh_pct,
                obs_3h.rh_pct,
            ]
        )
        x_list.append(feats)
        y_list.append([rain_label, obs_fut.temp_c, obs_fut.pressure_hpa])
        year_list.append(obs.year)

    return Dataset(
        raw=np.array(raw_list, dtype=np.float64),
        X=np.stack(x_list).astype(np.float32),
        Y=np.array(y_list, dtype=np.float32),
        years=np.array(year_list, dtype=np.int32),
    )
