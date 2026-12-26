"""Render the README's three panels from the adjacent benchmark snapshot."""
import json
from pathlib import Path
from statistics import median

here = Path(__file__).resolve().parent
data = json.loads((here / "results.json").read_text())


def series(group, key, value):
    rows = {}
    for run in data["runs"]:
        for item in run[group]:
            rows.setdefault(key(item), []).append(value(item))
    return {k: median(v) for k, v in rows.items()}


pool = series("pool", lambda p: (p["workload"], p["workers"]), lambda p: p["tasks_per_sec"])
memory = series("memory", lambda p: p["tasks"], lambda p: p["active"]["rss_kib"] / 1024)
sizes = {k: v / 1048576 for k, v in data["archive_bytes"].items()}
svg = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1000 344" role="img">',
       '<title>Throughput, process memory and static archive size</title>',
       '<rect width="1000" height="344" rx="16" fill="#101c31"/>',
       '<g font-family="DejaVu Sans, sans-serif" font-size="16" fill="#eff6ff">']


def label(x, y, text, size=16, color="#eff6ff", anchor="start"):
    svg.append(f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" fill="{color}">{text}</text>')


def panel(x, title, unit, values, color, fmt):
    label(x, 40, title, 21)
    label(x, 66, unit, 15, "#adbed7")
    for i, (name, value) in enumerate(values.items()):
        y = 100 + i * 49
        label(x, y, name)
        label(x+282, y, fmt.format(value), 17, color, "end")
        svg.append(f'<rect x="{x}" y="{y+9}" width="282" height="9" rx="4" fill="#2b3e59"/>')
        width = value * 282 / max(values.values())
        svg.append(f'<rect x="{x}" y="{y+9}" width="{width:.2f}" height="9" rx="4" fill="{color}"/>')


panel(26, "EnginePool", "Compute · tasks/s",
      {f"{n} worker" + ("s" if n > 1 else ""): pool["integration", n] for n in [1, 2, 4, 8]},
      "#4ee1c2", "{:,.0f}")
panel(359, "Active tasks", "Full · process RSS (MiB)",
      {f"{n:,} task" + ("s" if n > 1 else ""): v for n, v in sorted(memory.items())},
      "#81c4ff", "{:.2f}")
panel(692, "Build profiles", "libnebulabt.a (MiB)",
      {k.title(): v for k, v in sizes.items()}, "#ffc473", "{:.2f}")
label(692, 286, "Linux x86-64 · GCC 14.2", 15, "#adbed7")
label(692, 310, "Release · " + data["commit"][:7], 15, "#adbed7")
svg.append('</g></svg>')
(here / "overview.svg").write_text("\n".join(svg) + "\n")
