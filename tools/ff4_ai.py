#!/usr/bin/env python3
"""Extract the monster A.I. tables from the disassembly rip.

AICond      : 80 records x 4 bytes {type, invert|target, p1, p2}
AICondScript: 98 lists of condition indices, 0xFF-terminated
AIScript    : 254 lists of action indices, 0xFF-terminated
AIAction1/2 : action records, 0xFF-terminated
AICondHP    : 17 words, HP thresholds (0xFFFF = "hp == max")
"""
import json, re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
D = ROOT / "third_party/ff4/battle/data"

def blocks(path):
    """Yield (label, [bytes]) for each LABEL: .byte ... block."""
    txt = (D / path).read_text()
    out = []
    for m in re.finditer(r"^(\w+):[ \t]*\n((?:[ \t]*\.byte[^\n]*\n)+)", txt, re.M):
        vals = []
        for line in m.group(2).splitlines():
            if ".byte" not in line:
                continue
            body = line.split(".byte", 1)[1]
            vals += [int(x.strip().lstrip("$"), 16) for x in body.split(",") if x.strip()]
        out.append((m.group(1), vals))
    return out

def slist(path):
    """Lists that may wrap onto continuation lines, split on the NEXT label."""
    txt = (D / path).read_text()
    out = []
    for m in re.finditer(r"^(\w+):[ \t]*\n((?:[ \t]*\.byte[^\n]*\n)+)", txt, re.M):
        vals = []
        for line in m.group(1).splitlines():
            if ".byte" not in line:
                continue
            body = line.split(".byte", 1)[1]
            vals += [int(x.strip().lstrip("$"), 16) for x in body.split(",") if x.strip()]
        out.append(vals)
    return out

def main():
    condhp = [v for _, b in blocks("ai_cond_hp_en.asm") for v in (b[0] | (b[1] << 8),)]
    conds = [b[:4] for _, b in blocks("ai_cond.asm") if len(b) >= 4]
    condscripts = slist("ai_cond_script.asm")
    scripts = slist("ai_script_en.asm")
    act1 = slist("ai_action1_en.asm")
    act2 = slist("ai_action2_en.asm")
    data = {"condhp": condhp, "conds": conds, "condscripts": condscripts,
            "scripts": scripts, "actions1": act1, "actions2": act2}
    out = ROOT / "data/battle/ai.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(data))
    ok = (len(condhp) == 17 and len(conds) == 80 and len(condscripts) == 98
          and len(scripts) == 254 and len(act1) == 254 and len(act2) == 89)
    print(f"[ai] condhp {len(condhp)} conds {len(conds)} condscripts {len(condscripts)} "
          f"scripts {len(scripts)} act1 {len(act1)} act2 {len(act2)}")
    print("[ai] counts", "OK" if ok else "MISMATCH")
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main())
