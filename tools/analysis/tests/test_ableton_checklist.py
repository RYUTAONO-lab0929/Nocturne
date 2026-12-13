# SPDX-License-Identifier: AGPL-3.0-only
"""The Ableton Live checklist covers every MASTER_PLAN §17 item (NOC-QA-004, #65).

Not an audio test: it lives here because this is the Python suite CI already
runs (working directory tools/analysis, no extra dependencies). MASTER_PLAN §17
lists the host checks after "Verify (without touching the user's projects):",
separated by commas, up to the first full stop. docs/validation/ABLETON.md has,
between its checklist markers, one table row per check

    | Check | §17 item | Status | Automated evidence | Manual |

The checks fail when a §17 item has no row, appears twice or is misspelled;
when a status is not VERIFIED, PARTIAL or MANUAL; when a VERIFIED or PARTIAL
row names no test (a backticked file that exists plus a quoted test or CI step
name found in one of the files the row cites); when a quoted name is not in
those files or a cited file does not exist; when a PARTIAL or MANUAL row has no
manual check or names one without a "### M<n>" section; when a manual section
is used by no row; and when the table claims a MEASURED result.

Not checked: whether the manual steps are right (only running them in Live can
tell), and whether a quoted name is a whole TEST_CASE rather than part of one."""
import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
PLAN = ROOT / "docs" / "MASTER_PLAN.md"
CHECKLIST = ROOT / "docs" / "validation" / "ABLETON.md"

BEGIN = "<!-- checklist:begin -->"
END = "<!-- checklist:end -->"
STATUSES = {"VERIFIED", "PARTIAL", "MANUAL"}
NONE = "—"
LEAD = "Verify (without touching the user's projects):"


def plan_items(plan_text):
    """The §17 host checks, in order."""
    m = re.search(r"^## 17\.[^\n]*\n(.*?)(?=^## )", plan_text, flags=re.S | re.M)
    assert m, "MASTER_PLAN has no section 17"
    body = " ".join(m.group(1).split())
    assert LEAD in body, "§17 no longer introduces its list with the expected words"
    listed = body.split(LEAD, 1)[1].split(".", 1)[0]
    items = [i.strip() for i in listed.split(",") if i.strip()]
    assert len(items) == len(set(items)), "§17 lists an item twice"
    return items


def cells(line):
    return [c.strip() for c in line.strip().strip("|").split("|")]


def parse_table(text):
    """[(check, s17, status, evidence, manual, line number)] between the markers."""
    assert text.count(BEGIN) == 1 and text.count(END) == 1, "checklist markers missing or repeated"
    block = text.split(BEGIN, 1)[1].split(END, 1)[0]
    rows = []
    for n, line in enumerate(block.splitlines(), 1):
        if not line.startswith("|"):
            continue
        c = cells(line)
        if c[0] == "Check" or set("".join(c)) <= set("-: "):
            continue  # header and separator
        assert len(c) == 5, f"line {n}: row with {len(c)} cells: {line}"
        rows.append((*c, n))
    return rows


def is_path(token):
    return " " not in token and ("/" in token or re.fullmatch(r"[\w.-]+\.\w+", token) is not None) \
        and not token.startswith("-")


def problems(checklist_text, items, root=ROOT):
    """Every way the checklist fails §17 or its own rules, as messages."""
    out = []
    rows = parse_table(checklist_text)
    if not rows:
        return ["the checklist table is empty"]
    sections = set(re.findall(r"^### (M\d+) ·", checklist_text, flags=re.M))
    used_manual = set()
    covered = {}
    for check, s17, status, evidence, manual, line in rows:
        where = f"line {line} ({check})"
        if s17 != NONE:
            if s17 not in items:
                out.append(f"{where}: '{s17}' is not a §17 item")
            elif s17 in covered:
                out.append(f"{where}: §17 item '{s17}' also on line {covered[s17]}")
            else:
                covered[s17] = line
        if status not in STATUSES:
            out.append(f"{where}: status '{status}' is not one of {sorted(STATUSES)}")
        if "MEASURED" in " ".join((check, status, evidence, manual)):
            out.append(f"{where}: claims a MEASURED result")

        paths = [t for t in re.findall(r"`([^`]+)`", evidence) if is_path(t)]
        names = re.findall(r'"([^"]+)"', evidence)
        texts = []
        for p in paths:
            f = root / p
            if not f.is_file():
                out.append(f"{where}: cited file {p} does not exist")
            else:
                texts.append(f.read_text(encoding="utf-8"))
        for name in names:
            if not any(name in t for t in texts):
                out.append(f"{where}: \"{name}\" is not in the files the row cites")
        if status in ("VERIFIED", "PARTIAL") and not (texts and names):
            out.append(f"{where}: {status} without naming a test (a cited file and a quoted test or step name)")

        refs = re.findall(r"\bM\d+\b", manual)
        if status in ("PARTIAL", "MANUAL") and not refs:
            out.append(f"{where}: {status} without a manual check")
        for r in refs:
            used_manual.add(r)
            if r not in sections:
                out.append(f"{where}: manual check {r} has no '### {r} ·' section")
    for item in items:
        if item not in covered:
            out.append(f"§17 item '{item}' has no row")
    for s in sorted(sections - used_manual):
        out.append(f"manual check {s} is used by no row")
    return out


@pytest.fixture(scope="module")
def items():
    return plan_items(PLAN.read_text(encoding="utf-8"))


def test_plan_parser_reads_section_17(items):
    # 12 items when this test was written; a parser that stopped early shows here.
    assert len(items) >= 12
    assert items[0] == "VST3 recognised as instrument"
    assert "multi-instance" in items and "offline render" in items


def test_checklist_covers_section_17(items):
    found = problems(CHECKLIST.read_text(encoding="utf-8"), items)
    assert not found, "ABLETON.md does not cover MASTER_PLAN §17:\n" + "\n".join(found)


# The checks themselves can fail: small synthetic checklists with one fault each.
TOY_ITEMS = ["sound", "knobs"]
TOY_ROWS = [
    '| Plays | sound | PARTIAL | `docs/MASTER_PLAN.md` "Ableton Live verification" | M1 |',
    "| Knobs | knobs | MANUAL | — | M2 |",
    '| Extra | — | VERIFIED | `docs/MASTER_PLAN.md` "Install / update" | — |',
]
TOY_SECTIONS = ["### M1 · Sound", "### M2 · Knobs"]


def toy(rows=None, sections=None):
    rows = TOY_ROWS if rows is None else rows
    sections = TOY_SECTIONS if sections is None else sections
    head = ["| Check | §17 item | Status | Automated evidence | Manual |", "|---|---|---|---|---|"]
    return "\n".join([BEGIN, *head, *rows, END, *sections])


def test_toy_checklist_passes():
    assert problems(toy(), TOY_ITEMS) == []


def swap(i, old, new):
    rows = list(TOY_ROWS)
    rows[i] = rows[i].replace(old, new)
    return rows


@pytest.mark.parametrize(
    "fault, rows, sections, expect",
    [
        ("missing item", TOY_ROWS[1:], None, "'sound' has no row"),
        ("misspelled item", swap(0, "| sound |", "| sounds |"), None, "not a §17 item"),
        ("item twice", TOY_ROWS + [TOY_ROWS[1]], None, "also on line"),
        ("bad status", swap(1, "MANUAL", "DONE"), None, "is not one of"),
        ("verified without a test", swap(2, '`docs/MASTER_PLAN.md` "Install / update"', "by hand"), None, "without naming a test"),
        ("verified with a path only", swap(2, ' "Install / update"', ""), None, "without naming a test"),
        ("unknown test name", swap(0, "Ableton Live verification", "No such test"), None, "not in the files"),
        ("missing file", swap(0, "docs/MASTER_PLAN.md", "docs/NOPE.md"), None, "does not exist"),
        ("partial without manual", swap(0, "| M1 |", "| — |"), None, "without a manual check"),
        ("manual without section", swap(1, "M2", "M9"), None, "has no '### M9 ·' section"),
        ("unused section", None, TOY_SECTIONS + ["### M3 · Spare"], "M3 is used by no row"),
        ("measured claim", swap(1, "| — | M2 |", "| MEASURED in Live | M2 |"), None, "MEASURED"),
    ],
)
def test_checker_catches(fault, rows, sections, expect):
    found = problems(toy(rows, sections), TOY_ITEMS)
    assert any(expect in p for p in found), f"{fault}: not caught, got {found}"


def test_plan_parser_refuses_a_reworded_section():
    with pytest.raises(AssertionError, match="expected words"):
        plan_items("## 17. Ableton Live verification\nCheck: a, b.\n## 18. Loop\n")
