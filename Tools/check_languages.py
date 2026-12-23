"""Checks Resources/lang/strings.txt against the source code:  python Tools/check_languages.py
Every text shown through TRANS ("...") or trf ("..."), and every help line, needs a Spanish and a French version."""
import pathlib, re, sys

root = pathlib.Path(__file__).resolve().parent.parent
problems, texts = [], {}
lines = (root / "Resources/lang/strings.txt").read_text(encoding="utf-8").split("\n")
i = 0
while i < len(lines):
    if not lines[i] or lines[i].startswith("##"):
        i += 1
        continue
    group = lines[i:i + 3]
    if len(group) < 3 or not all(group) or (i + 3 < len(lines) and lines[i + 3]):
        problems.append(f"line {i + 1}: needs exactly three lines, then an empty one: {lines[i][:60]}")
        while i < len(lines) and lines[i]:
            i += 1
        continue
    en, es, fr = group
    if en in texts:
        problems.append(f"line {i + 1}: twice: {en[:60]}")
    texts[en] = (es, fr)
    for code, other in (("es", es), ("fr", fr)):
        for mark in (r"%[1-9]", r"\{\w+\}", r"\\n"):
            if sorted(re.findall(mark, en)) != sorted(re.findall(mark, other)):
                problems.append(f"line {i + 1}: {code} has other {mark} marks: {en[:60]}")
        for kind in ("# ", "- "):
            if en.startswith(kind) != other.startswith(kind):
                problems.append(f"line {i + 1}: {code} must start with '{kind}' too")
        if (" | " in en) != (" | " in other):
            problems.append(f"line {i + 1}: {code} needs the same ' | '")
    i += 4

literal = r'"(?:[^"\\\n]|\\.)*"(?:\s*"(?:[^"\\\n]|\\.)*")*'
def value(source):
    return "".join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', source)).replace('\\"', '"').replace("\\\\", "\\")

used = set()
for path in sorted((root / "Source").glob("*.*")):
    if path.name == "Language.h":   # its comments mention TRANS ("...")
        continue
    code = path.read_text(encoding="utf-8")
    found = [value(m) for m in re.findall(r"\b(?:TRANS|trf) \(\s*(" + literal + ")", code)]
    if path.name == "HelpView.cpp":
        table = code[code.index("helpTopics()"):code.index("class HelpView::Page")]
        table = re.sub(r"(?m)^\s*#.*$", "", table)
        found += [v for v in (value(m) for m in re.findall(r'"(?:[^"\\\n]|\\.)*"', table)) if v and not v.endswith(" ")]   # ("# AlienCovers " + version)
    for text in found:
        used.add(text)
        if text not in texts:
            problems.append(f"{path.name}: not translated: {text[:90]}")

print("\n".join(problems) or f"ALL PASSED: {len(texts)} texts in English, Spanish and French, {len(used)} of them used directly")
sys.exit(bool(problems))