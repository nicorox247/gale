#!/usr/bin/env python3
"""Download and audit 2018-2025 hourly Central Park (KNYC) ASOS observations from IEM."""

from __future__ import annotations

import csv
import math
import pathlib
import sys
import urllib.parse
import urllib.request
from collections import Counter

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
RAW_CSV = REPO_ROOT / "data" / "knyc_raw.csv"

IEM_BASE = "https://mesonet.agron.iastate.edu/cgi-bin/request/asos.py"
INHG_TO_HPA = 33.8638866667


def build_url() -> str:
    params = [
        ("station", "NYC"),
        ("data", "tmpc"),
        ("data", "dwpc"),
        ("data", "relh"),
        ("data", "alti"),
        ("data", "mslp"),
        ("data", "p01i"),
        ("year1", "2018"),
        ("month1", "1"),
        ("day1", "1"),
        ("year2", "2026"),
        ("month2", "1"),
        ("day2", "1"),
        ("tz", "Etc/UTC"),
        ("format", "onlycomma"),
        ("latlon", "no"),
        ("elev", "no"),
        ("missing", "M"),
        ("trace", "T"),
        ("direct", "no"),
        ("report_type", "3"),  # Routine hourly METARs only (excludes SPECI specials)
    ]
    return f"{IEM_BASE}?{urllib.parse.urlencode(params)}"


def download(force: bool = False) -> pathlib.Path:
    RAW_CSV.parent.mkdir(parents=True, exist_ok=True)
    if RAW_CSV.exists() and not force:
        print(f"[fetch] Using cached {RAW_CSV} ({RAW_CSV.stat().st_size:,} bytes)")
        return RAW_CSV

    url = build_url()
    print(f"[fetch] Downloading KNYC 2018-2025 routine hourly ASOS from IEM...")
    req = urllib.request.Request(url, headers={"User-Agent": "gale-weather-project/1.0"})
    with urllib.request.urlopen(req, timeout=120) as resp:
        data = resp.read()
    RAW_CSV.write_bytes(data)
    print(f"[fetch] Saved {RAW_CSV} ({len(data):,} bytes)")
    return RAW_CSV


def audit(path: pathlib.Path) -> None:
    cols = ["tmpc", "dwpc", "relh", "alti", "mslp", "p01i"]
    missing = Counter()
    trace = Counter()
    years = Counter()
    diffs: list[float] = []
    total = 0
    first_ts = ""
    last_ts = ""

    with path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            total += 1
            ts = row["valid"]
            if not first_ts:
                first_ts = ts
            last_ts = ts
            years[ts[:4]] += 1
            for c in cols:
                v = row[c].strip()
                if v in ("", "M"):
                    missing[c] += 1
                elif v == "T":
                    trace[c] += 1
            if row["alti"] not in ("", "M") and row["mslp"] not in ("", "M"):
                alti_hpa = float(row["alti"]) * INHG_TO_HPA
                mslp_hpa = float(row["mslp"])
                diffs.append(abs(alti_hpa - mslp_hpa))

    print(f"\n[audit] Total routine hourly rows: {total:,} ({first_ts} .. {last_ts})")
    print("[audit] Rows per year:", dict(sorted(years.items())))
    print("[audit] Missing ('M') counts:")
    for c in cols:
        pct = 100.0 * missing[c] / max(total, 1)
        extra = f", trace ('T'): {trace[c]:,}" if trace[c] else ""
        print(f"  {c:5s}: {missing[c]:6,} ({pct:5.2f}%){extra}")
    if diffs:
        mean_diff = sum(diffs) / len(diffs)
        max_diff = max(diffs)
        print(
            f"[audit] |alti_hpa - mslp| across {len(diffs):,} paired rows: "
            f"mean={mean_diff:.2f} hPa, max={max_diff:.2f} hPa"
        )


def main() -> None:
    force = "--force" in sys.argv
    path = download(force=force)
    audit(path)


if __name__ == "__main__":
    main()
