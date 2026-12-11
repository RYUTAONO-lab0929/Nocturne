#!/usr/bin/env python3
"""Idempotently sync project/backlog.json to GitHub labels, milestones and issues.

Each backlog task has a unique Task ID; an issue is matched by the "[TASK-ID]"
prefix in its title, so re-running never creates duplicates. Issue numbers are
written back into backlog.json. Tasks with status "done" get their verification
result posted and are closed. Requires an authenticated `gh` CLI.

usage: scripts/sync_issues.py [--dry-run]
"""
import json
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
BACKLOG = ROOT / "project" / "backlog.json"
REPO = "RYUTAONO-lab0929/Nocturne"
DRY = "--dry-run" in sys.argv

LABELS = {
    "area:research": "5319e7", "area:dsp": "1d76db", "area:oscillator": "0e8a16", "area:filter": "0e8a16",
    "area:modulation": "0e8a16", "area:vintage": "0e8a16", "area:effects": "0e8a16", "area:gui": "c5a15c",
    "area:midi": "006b75", "area:presets": "c5a15c", "area:testing": "fbca04", "area:performance": "fbca04",
    "area:ci": "bfd4f2", "area:release": "bfd4f2", "priority:p0": "b60205", "priority:p1": "d93f0b",
    "priority:p2": "fef2c0", "status:ready": "0e8a16", "status:in-progress": "1d76db", "status:review": "5319e7",
    "status:blocked": "000000", "status:needs-hardware": "4b281a", "type:feature": "a2eeef", "type:bug": "d73a4a",
    "type:research": "d4c5f9", "type:refactor": "cfd3d7",
}
MILESTONES = [
    "M0 — Repository and Development Infrastructure", "M1 — Research and Complete Specification",
    "M2 — DSP Core and Basic Synthesizer", "M3 — High-Fidelity Analog Modeling",
    "M4 — Modulation and Performance Features", "M5 — Effects and Sequencing", "M6 — Nocturne GUI",
    "M7 — Presets and DAW Integration", "M8 — Quality Assurance and Optimization",
    "M9 — Installable macOS Release", "M10 — Hardware Calibration and Emulation Fidelity",
]


def gh(*args, check=True):
    if DRY and args[0] in ("issue", "label", "api") and args[1] in ("create", "close", "comment", "edit", "-X"):
        print("DRY:", " ".join(args)[:160])
        return ""
    r = subprocess.run(["gh", *args], capture_output=True, text=True)
    if check and r.returncode != 0:
        raise SystemExit(f"gh {' '.join(args[:3])} failed: {r.stderr.strip()}")
    return r.stdout


def ensure_labels():
    existing = {l["name"] for l in json.loads(gh("label", "list", "-R", REPO, "--limit", "200", "--json", "name"))}
    for name, color in LABELS.items():
        if name not in existing:
            gh("label", "create", name, "-R", REPO, "--color", color)


def ensure_milestones():
    existing = {m["title"]: m["number"] for m in json.loads(gh("api", f"repos/{REPO}/milestones?state=all&per_page=100"))}
    for title in MILESTONES:
        if title not in existing:
            out = gh("api", "-X", "POST", f"repos/{REPO}/milestones", "-f", f"title={title}")
            if out:
                existing[title] = json.loads(out)["number"]
    return existing


def body(t, by_id):
    def deps():
        if not t.get("deps"):
            return "None"
        return ", ".join(f"{d} (#{by_id[d]['issue']})" if by_id.get(d, {}).get("issue") else d for d in t["deps"])

    def bullets(items):
        return "\n".join(f"- {x}" for x in items) if items else "- (none)"

    return f"""**Task ID:** `{t['id']}`
**Agent:** {t['agent']} · **Priority:** {t['priority']} · **Dependencies:** {deps()}

### Background
{t['background']}

### Goal
{t['goal']}

### References
{bullets(t.get('refs', []))}

### Implementation
{bullets(t.get('impl', []))}

### Files
{bullets(t.get('files', []))}

### Test method
{bullets(t.get('tests', []))}

### Acceptance criteria
{chr(10).join('- [ ] ' + a for a in t.get('acceptance', []))}

### Definition of Done
Code + tests merged via green-CI PR, independently reviewed, parity matrix / parameter matrix updated, verification recorded below.

### Risks
{bullets(t.get('risks', []))}

### Verification results
{t.get('verification', '_Not yet verified._')}
"""


def main():
    data = json.loads(BACKLOG.read_text())
    tasks = data["tasks"]
    ids = [t["id"] for t in tasks]
    if len(ids) != len(set(ids)):
        raise SystemExit("duplicate Task IDs in backlog.json")
    by_id = {t["id"]: t for t in tasks}
    ensure_labels()
    ensure_milestones()
    issues = json.loads(gh("issue", "list", "-R", REPO, "--state", "all", "--limit", "1000", "--json", "number,title,state"))
    by_task = {}
    for i in issues:
        if i["title"].startswith("["):
            by_task[i["title"][1:].split("]")[0]] = i

    for t in tasks:  # pass 1: create missing issues
        found = by_task.get(t["id"])
        if found:
            t["issue"] = found["number"]
            continue
        labels = t["labels"] + [t["priority"], {"done": "status:review", "blocked": "status:blocked",
                                                "needs-hardware": "status:needs-hardware"}.get(t["status"], "status:ready")]
        out = gh("issue", "create", "-R", REPO, "--title", f"[{t['id']}] {t['title']}", "--body", body(t, by_id),
                 "--label", ",".join(sorted(set(labels))), "--milestone", t["milestone"])
        if out:
            t["issue"] = int(out.strip().rsplit("/", 1)[-1])
            by_task[t["id"]] = {"number": t["issue"], "state": "OPEN"}
            print(f"created #{t['issue']} {t['id']}")
            time.sleep(2)  # stay under GitHub secondary rate limits

    for t in tasks:  # pass 2: refresh bodies (dependency links) and close finished tasks
        if not t.get("issue"):
            continue
        gh("issue", "edit", str(t["issue"]), "-R", REPO, "--body", body(t, by_id))
        if t["status"] == "done" and by_task[t["id"]]["state"] == "OPEN":
            gh("issue", "comment", str(t["issue"]), "-R", REPO, "--body", "Verified and closed.\n\n" + t.get("verification", ""))
            gh("issue", "edit", str(t["issue"]), "-R", REPO, "--remove-label", "status:review,status:ready,status:in-progress", check=False)
            gh("issue", "close", str(t["issue"]), "-R", REPO)
            print(f"closed #{t['issue']} {t['id']}")

    if not DRY:
        BACKLOG.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    main()
