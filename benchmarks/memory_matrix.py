"""Use one Linux process per measurement. Emit raw JSON Lines to stdout."""
import argparse
import json
from pathlib import Path
import subprocess


def measure(executable, repeat):
    cases = [(n, "base") for n in (1, 100, 1000, 10000)]
    cases += [(1000, mode) for mode in ("blackboard", "trace", "timer")]
    cases.append((64, "retention"))
    for iteration in range(repeat):
        for count, mode in cases:
            raw = subprocess.check_output([executable, str(count), mode], timeout=180, text=True)
            row = json.loads(raw)
            if row["tasks"] != count or row["mode"] != mode:
                raise ValueError("unexpected benchmark result")
            row["iteration"] = iteration + 1
            for key in ("rss_kib", "heap_bytes"):
                if row["active"][key] is not None:
                    row["active_delta_" + key] = row["active"][key] - row["idle"][key]
            yield row


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--repeat", type=int, default=1)
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error("repeat must be positive")
    for record in measure(args.executable.resolve(), args.repeat):
        print(json.dumps(record, separators=(",", ":")), flush=True)
