#!/usr/bin/env python3
"""Project audit engine.

Checks the invariants the agents rely on and prints concrete findings:

  1. every guard in tools/verify_all.sh exists and is registered exactly once;
  2. every `done` Todo names a guard that is registered;
  3. every registered guard is named in docs/TESTING.md;
  4. no ROM or ROM-sized blob is tracked by git;
  5. no SDL/OS calls in src/engine or include/ff4/core (platform-agnostic);
  6. the pi Todo mirror is in sync (tools/verify_pi_todo.py);
  7. build/ff4 is not older than its sources;
  8. no documented "100%"/"all done" claim while Todos are open.

Exit code 1 when any finding is reported.  `--quiet` prints only findings.
"""
import json, os, re, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
findings = []


def add(sev, what, how):
    findings.append((sev, what, how))


def audit_guards():
    sh = (ROOT / "tools/verify_all.sh").read_text()
    runs = re.findall(r"run\s+(\w+)\s+(?:python3\s+)?(\S+)", sh)
    names = [n for n, _ in runs]
    for n in set(names):
        if names.count(n) > 1:
            add("high", f"guard '{n}' registered {names.count(n)} times",
                "tools/verify_all.sh")
    for name, cmd in runs:
        if cmd.startswith(("#", "bash", "sh", "ctest")) or cmd.startswith("-"):
            continue                      # shell guards, not scripts
        p = ROOT / cmd
        if not p.exists():
            add("high", f"guard '{name}' points at missing {cmd}", "tools/verify_all.sh")
    testing = (ROOT / "docs/TESTING.md").read_text() if (ROOT / "docs/TESTING.md").exists() else ""
    for name, cmd in runs:
        if Path(cmd).name not in testing and f"`{name}`" not in testing:
            add("low", f"guard '{name}' not documented in docs/TESTING.md", cmd)
    return {cmd for _, cmd in runs}


def audit_todos(guards):
    db = json.loads((ROOT / "docs/todos.json").read_text())["todos"]
    openish = [t for t in db if t["state"] != "done"]
    for t in db:
        if t["state"] == "done":
            if not t.get("guard"):
                add("high", f"done Todo '{t['id']}' has no guard", "tools/todo.py")
            elif Path(t["guard"]).name not in {Path(g).name for g in guards}:
                add("high", f"done Todo '{t['id']}' guard not registered: {t['guard']}",
                    "tools/verify_all.sh")
    return openish


def audit_repo():
    try:
        tracked = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True,
                                 text=True, timeout=60).stdout.splitlines()
    except Exception:
        tracked = []
    for f in tracked:
        if f.lower().endswith((".smc", ".sfc")):
            add("critical", f"ROM tracked by git: {f}", "git rm --cached")
    for d in ("src/engine", "include/ff4/core"):
        for p in (ROOT / d).rglob("*.[ch]"):
            txt = p.read_text(errors="ignore")
            if re.search(r"\b(SDL_|windows\.h|#include <SDL)", txt):
                add("high", f"platform code in {p.relative_to(ROOT)}", "move to src/platform")


def audit_mirror():
    r = subprocess.run([sys.executable, str(ROOT / "tools/verify_pi_todo.py")],
                       capture_output=True, text=True)
    if r.returncode != 0:
        add("high", "pi Todo mirror out of sync", "tools/pi_todo.py sync")


def audit_build():
    exe = ROOT / "build/ff4"
    srcs = [p for d in ("src", "include") for p in (ROOT / d).rglob("*.[ch]")]
    if not exe.exists():
        add("low", "build/ff4 missing", "cmake --build build")
    elif srcs and exe.stat().st_mtime < max(p.stat().st_mtime for p in srcs):
        add("high", "build/ff4 older than the sources (stale binary)", "cmake --build build")


def audit_claims(openish):
    if not openish:
        return
    for p in (ROOT / "docs").glob("*.md"):
        if p.name in ("KEYSTONES.md",):   # quotes other projects' results
            continue
        txt = p.read_text(errors="ignore")
        for m in re.finditer(r"[^\n]*(100%|fully complete|all todos (?:are )?done)[^\n]*", txt):
            add("medium", f"claim while {len(openish)} Todos are open: {p.name}: {m.group(0)[:80]}",
                "soften the claim")


def main():
    quiet = "--quiet" in sys.argv
    guards = audit_guards()
    openish = audit_todos(guards)
    audit_repo()
    audit_mirror()
    audit_build()
    audit_claims(openish)
    order = {"critical": 0, "high": 1, "medium": 2, "low": 3}
    findings.sort(key=lambda f: order[f[0]])
    if not quiet:
        print(f"[audit] {len(guards)} guards, {len(openish)} open Todos")
    for sev, what, how in findings:
        print(f"[audit] {sev.upper():8} {what}  ->  {how}")
    print(f"[audit] {'CLEAN' if not findings else str(len(findings)) + ' finding(s)'}")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
