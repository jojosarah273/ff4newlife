#!/usr/bin/env python3
"""Regenerate the guard inventory inside docs/TESTING.md from verify_all.sh.

Everything between the GUARDS markers is generated, so the documentation can
never drift from the actual suite.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SH = ROOT / "tools/verify_all.sh"
DOC = ROOT / "docs/TESTING.md"
BEGIN, END = "<!-- GUARDS:BEGIN -->", "<!-- GUARDS:END -->"


def main():
    runs = re.findall(r"run\s+(\w+)\s+(\S+)", SH.read_text())
    lines = ["| guard | command |", "|---|---|"]
    for name, cmd in runs:
        lines.append(f"| `{name}` | `{cmd}` |")
    block = BEGIN + "\n" + "\n".join(lines) + "\n" + END + "\n"
    txt = DOC.read_text() if DOC.exists() else "# Testing\n\n"
    if BEGIN in txt and END in txt:
        txt = re.sub(re.escape(BEGIN) + r".*?" + re.escape(END) + r"\n?",
                     block, txt, flags=re.S)
    else:
        txt += "\n## Guard inventory (generated)\n\n" + block
    DOC.write_text(txt)
    print(f"[guards] wrote {len(runs)} guards into {DOC.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
