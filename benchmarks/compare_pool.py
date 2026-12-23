"""Rotate release binaries on one host and summarize matching workloads."""
import argparse
import json
from pathlib import Path
import statistics
import subprocess


def run(executable):
    output = subprocess.check_output([str(executable.resolve())], text=True, timeout=180)
    cases = {}
    for line in output.splitlines():
        row = json.loads(line)
        key = row["workload"], row["workers"]
        if (key in cases or row["tasks"] != 8192 or len(row["per_worker"]) != key[1]
                or sum(row["per_worker"]) != row["tasks"] or row["tasks_per_sec"] <= 0):
            raise ValueError(f"invalid measurements for {key}")
        cases[key] = row
    if set(cases) != {(name, n) for name in ("empty", "integration") for n in (1, 2, 4, 8)}:
        raise ValueError("incomplete workload matrix")
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executables", type=Path, nargs="+")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--raw", type=Path, help="save per-run JSON lines to a new file")
    args = parser.parse_args()
    paths = args.executables
    if args.rounds < 1 or len({p.resolve() for p in paths}) != len(paths):
        parser.error("positive rounds and distinct executable paths required")
    samples = {}
    raw = args.raw.open("x", encoding="utf-8") if args.raw else None
    try:
        for iteration in range(args.rounds):
            start = iteration % len(paths)
            for path in paths[start:] + paths[:start]:
                for key, row in run(path).items():
                    samples.setdefault((*key, str(path)), []).append(row)
                    if raw:
                        print(json.dumps(dict(row, binary=str(path), round=iteration + 1)),
                              file=raw, flush=True)
    finally:
        if raw:
            raw.close()
    for (name, workers, binary), rows in sorted(samples.items()):
        print(json.dumps(dict(workload=name, workers=workers, binary=binary,
                              rounds=len(rows), **{
                                  metric: statistics.median(r[metric] for r in rows)
                                  for metric in ("tasks_per_sec", "submit_p99_us")
                              })))


if __name__ == "__main__":
    main()
