"""Packs the page, the engine and the measured dyno curves into one HTML file that needs nothing else.

    python3 pack.py <ngen_web.js> <curves.json> <out.html>
"""

import json
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))


def read(path):
    with open(path, encoding="utf-8") as file:
        return file.read()


def explained():
    """The words that Studio shows too: from the key to a title and a text."""
    rows = re.findall(r"^\{ (.*) \},$", read(os.path.join(here, "..", "explain.inc")), re.M)
    return {key: [title, text] for key, title, text in (json.loads(f"[{row}]") for row in rows)}


def themes():
    """The colours that Studio has too: a list of objects, with the names that index.html and Studio use."""
    names = "key title ground deep hover bright pale face ink soft field over line box lit lit_ink steel pedal accent red".split()
    rows = re.findall(r"^\{ (.*) \},$", read(os.path.join(here, "..", "themes.inc")), re.M)
    return [dict(zip(names, json.loads(f"[{row}]"), strict=True)) for row in rows]


core, curves, out = sys.argv[1:]
page = read(os.path.join(here, "index.html"))
parts = {
    "CORE": read(core),
    "PARTS": read(os.path.join(here, "parts.js")),
    "PLAN": read(os.path.join(here, "plan.js")),
    "ENGINE3D": read(os.path.join(here, "rotary3d.js")) + read(os.path.join(here, "engine3d.js")),
    "WORKER": read(os.path.join(here, "worker.js")),
    "SPEAKER": read(os.path.join(here, "speaker.js")),
    "EXPLAIN": "const EXPLAIN = " + json.dumps(explained(), ensure_ascii=False, separators=(",", ":")) + ";\n" + read(os.path.join(here, "explain.js")),
    "THEMES": json.dumps(themes(), separators=(",", ":")),
    "CURVES": json.dumps(json.loads(read(curves)), separators=(",", ":")),
}
for name, text in parts.items():
    # A script block ends at the first closing tag, whatever is around it.
    assert "</script" not in text and "<!--" not in text, name
    mark = "{{" + name + "}}"
    assert page.count(mark) == 1, name
    page = page.replace(mark, text)
os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
with open(out, "w", encoding="utf-8") as file:
    file.write(page)
print(f"{out}: {len(page.encode()) / 1e6:.1f} MB")
