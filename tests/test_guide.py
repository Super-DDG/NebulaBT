"""Check reader-facing links and run the documented examples against an installed SDK."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]


def read(path):
    return (root / path).read_text(encoding="utf-8")


def block(path, language):
    return read(path).split("```" + language + "\n", 1)[1].split("\n```", 1)[0] + "\n"


en = "docs/tutorials/en/README.md"
zh = "docs/tutorials/zh-CN/README.md"


def snippets(path):
    return re.findall(r"```(?:bash|cmake|cpp)\n(.*?)\n```", read(path), re.S)


if snippets(en) != snippets(zh) or snippets("README.md") != snippets("README.zh-CN.md"):
    raise ValueError("English and Chinese examples differ")

for doc in ("README.md", "README.zh-CN.md", "docs/START_HERE.md", "examples/README.md",
            "docs/README.md", "docs/tutorials/README.md", en, zh, "ARCHITECTURE.md",
            "docs/DESIGN.md", "docs/history/DESIGN.md"):
    for url in re.findall(r'(?:\]\(|src(?:set)?=")([^)"\s]+)', read(doc)):
        if url.startswith(("https://", "#")):
            continue
        target = (root / doc).parent / url.split("#", 1)[0]
        if not target.exists():
            raise FileNotFoundError(f"{doc} links to {url}")

with tempfile.TemporaryDirectory() as tmp:
    app = Path(tmp)
    (app / "CMakeLists.txt").write_text(block(en, "cmake"))
    for code in (read("examples/inspection.cpp"), block("README.md", "cpp"),
                 block("docs/USAGE.md", "cpp")):
        (app / "main.cpp").write_text(code)
        subprocess.run(["cmake", "-S", tmp, "-B", app / "out",
                        "-DCMAKE_PREFIX_PATH=" + str(Path(sys.argv[1]).resolve())], check=True)
        subprocess.run(["cmake", "--build", app / "out"], check=True)
        subprocess.run([app / "out/my_app"], timeout=10, check=True)
