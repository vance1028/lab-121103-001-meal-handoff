#!/usr/bin/env python3
"""Generate a scaled drill bundle for the meal-forensics performance check.

Copies the frozen synthetic bundle (all CSV tables and device traces) and expands
the `admissions.csv` for one run to N reservations while keeping the SAME sensor
inputs (device TSV/stock files unchanged), matching the acceptance scenario:
"4096 次预约和同一组传感器输入".

Run with the isolated interpreter:  python3 -I scripts/make_scale_dataset.py \
    --src samples --dst /tmp/mf-scale/samples --n 4096
"""
import argparse
import csv
import os
import random
import shutil
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default="samples")
    ap.add_argument("--dst", required=True)
    ap.add_argument("--run", default="boundary")
    ap.add_argument("--n", type=int, default=4096)
    ap.add_argument("--seed", type=int, default=20261212)
    args = ap.parse_args()

    src = Path(args.src).resolve()
    dst = Path(args.dst).resolve()
    if dst.exists():
        shutil.rmtree(dst)
    dst.mkdir(parents=True)

    # copy every CSV table verbatim
    for p in src.glob("*.csv"):
        shutil.copy2(p, dst / p.name)
    # copy device run directories (same sensor inputs)
    for d in src.iterdir():
        if d.is_dir():
            shutil.copytree(d, dst / d.name)

    adm = dst / "admissions.csv"
    with adm.open(newline="", encoding="utf-8") as f:
        rows = list(csv.reader(f))
    header, data = rows[0], rows[1:]
    run_idx = header.index("run")
    existing = [r for r in data if r[run_idx] == args.run]
    keep = [r for r in data if r[run_idx] != args.run]
    have = len(existing)
    rng = random.Random(args.seed)
    meals = ["51", "52", "53", "54"]
    devs = ["rear", "front+rear"]
    added = 0
    i = 1
    while have + added < args.n:
        rid = f"B{90000 + i:05d}"
        meal = rng.choice(meals)
        first = rng.randint(10, 80)
        last = min(100, first + rng.randint(15, 40))
        dev = rng.choice(devs)
        keep.append([args.run, rid, meal, str(first), str(last), "1", dev])
        added += 1
        i += 1
    with adm.open("w", newline="", encoding="utf-8") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(header)
        w.writerows(existing + keep)
    print(f"wrote {adm}: {len(existing)+len(keep)} reservations for run={args.run} "
          f"({len(existing)} frozen + {len(keep)} synthetic); sensor inputs unchanged")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
