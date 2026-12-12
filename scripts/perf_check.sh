#!/usr/bin/env bash
# Performance acceptance: 4096 reservations, same sensor inputs, one CPU, 128 MiB RSS,
# 60 s wall clock, from reading field files to redeemable credentials.
set -eu
cd "$(dirname "$0")/.."

N="${1:-4096}"
SRC="${SCALE_SRC:-samples}"
ROOT="/tmp/mf-scale/samples"
OUT="/tmp/mf-scale/out"

python3 -I scripts/make_scale_dataset.py --src "$SRC" --dst "$ROOT" --n "$N"

rm -rf "$OUT"
# ru_maxrss (KiB) of the child is reported by the wrapper below.
python3 -I - "$ROOT" "$OUT" <<'PY'
import resource, subprocess, sys, time
root, out = sys.argv[1], sys.argv[2]
cmd = ["taskset", "-c", "0", "./build/meal-forensics", "analyze",
       "--root", root, "--out", out, "--no-bench", "--quiet"]
t0 = time.monotonic()
p = subprocess.run(cmd, cwd="/workspace", capture_output=True, text=True)
dt = time.monotonic() - t0
ru = resource.getrusage(resource.RUSAGE_CHILDREN)
print(p.stdout, end="")
print(p.stderr, end="", file=sys.stderr)
print(f"elapsed={dt:.3f}s child_maxrss={ru.ru_maxrss} KiB ({ru.ru_maxrss/1024:.1f} MiB) rc={p.returncode}")
sys.exit(p.returncode)
PY

echo "--- credential count:"
wc -l "$OUT/credentials.jsonl"
echo "--- report json valid:"
python3 -I -c "import json; d=json.load(open('$OUT/report.json')); print('runs', [r['run'] for r in d['results']])"
