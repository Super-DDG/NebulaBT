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
    return re.findall(r"```(?:bash|cmake|cpp|xml|sh)\n(.*?)\n```", read(path), re.S)


if snippets(en) != snippets(zh) or snippets("README.md") != snippets("README.zh-CN.md"):
    raise ValueError("English and Chinese examples differ")


# The first listing is compiled below. Both shorter listings come from the queue lesson.
listings = re.findall(r"```cpp\n(.*?)\n```", read("README.md"), re.S)
queue_lines = "\n".join(line.strip() for line in read("examples/learning/queue.cpp").splitlines())
for excerpt in listings[1:]:
    if "\n".join(line.strip() for line in excerpt.splitlines()) not in queue_lines:
        raise ValueError("README camera queue excerpt differs from the example")


def handbook(language):
    folder = root / "docs" / language
    return {p.relative_to(folder) for p in folder.rglob("*.md")}


pages = handbook("en")
if not pages or pages != handbook("zh-CN"):
    raise ValueError("Handbook translations are missing")
for page in pages:
    english = Path("docs/en") / page
    chinese = Path("docs/zh-CN") / page
    if snippets(english) != snippets(chinese):
        raise ValueError(f"Translated examples differ in {page}")

if block("docs/en/tutorials/actions.md", "xml") != read("examples/learning/label.xml"):
    raise ValueError("The tutorial XML differs from the installed SDK example")


for topic, source in (("actions", "label"), ("async", "sensor"), ("scheduling", "queue")):
    excerpt = block(f"docs/en/tutorials/{topic}.md", "cpp")
    if excerpt not in read(f"examples/learning/{source}.cpp"):
        raise ValueError(f"Stale C++ excerpt in {topic}")


def anchors(path):
    source = read(path)
    ids = set(re.findall(r'<a id="([^"]+)"', source))
    for heading in re.findall(r"^#{1,6} (.+)$", source, re.M):
        ids.add(re.sub(r"[^\w -]", "", heading.lower()).replace(" ", "-"))
    return ids


def check_links(doc):
    # Ignore fenced examples and inline lambdas such as [](const Event& e).
    prose = re.sub(r"^```.*?^```[ \t]*$", "", read(doc), flags=re.M | re.S)
    prose = re.sub(r"`[^`\n]*`", "", prose)
    for url in re.findall(r'(?:\]\(|src(?:set)?=")([^)"\s]+)', prose):
        if url.startswith(("https://", "http://", "mailto:")):
            continue
        path, _, fragment = url.partition("#")
        target = doc.parent / path if path else doc
        if not target.exists():
            raise FileNotFoundError(f"{doc} links to {url}")
        if fragment and target.suffix == ".md" and fragment not in anchors(target):
            raise ValueError(f"{doc} has a missing anchor in {url}")


for document in [*sorted((root / "docs").rglob("*.md")),
                 root / "README.md", root / "README.zh-CN.md", root / "ARCHITECTURE.md",
                 root / "examples/README.md", root / "studio/README.md"]:
    check_links(document)


with tempfile.TemporaryDirectory() as tmp:
    app = Path(tmp)
    (app / "CMakeLists.txt").write_text(block(en, "cmake"))
    for code in (read("examples/inspection.cpp"), block("README.md", "cpp"),
                 block("docs/en/tutorials/actions.md", "cpp"),
                 block("docs/architecture/EXECUTORS.md", "cpp"), block("docs/architecture/SCHEDULING.md", "cpp")):
        (app / "main.cpp").write_text(code)
        subprocess.run(["cmake", "-S", tmp, "-B", app / "out",
                        "-DCMAKE_PREFIX_PATH=" + str(Path(sys.argv[1]).resolve())], check=True)
        subprocess.run(["cmake", "--build", app / "out"], check=True)
        subprocess.run([app / "out/my_app"], timeout=10, check=True)

    lessons = app / "lessons"
    subprocess.run(["cmake", "-S", root / "examples/learning", "-B", lessons,
                    "-DCMAKE_PREFIX_PATH=" + str(Path(sys.argv[1]).resolve())], check=True)
    subprocess.run(["cmake", "--build", lessons, "-j", "2"], check=True)
    expected = {"label": "QA-P42", "sensor": "read=Succeeded canceled=Canceled",
                "queue": "camera: A -> C -> B", "workflow": "completed: 3"}
    for name, output in expected.items():
        result = subprocess.run([lessons / name], cwd=lessons, check=True,
                                stdout=subprocess.PIPE, text=True, timeout=10)
        if output not in result.stdout.splitlines():
            raise ValueError(f"{name} expected {output!r}, got {result.stdout!r}")
