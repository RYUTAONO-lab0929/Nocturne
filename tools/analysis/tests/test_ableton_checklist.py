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
row names no test: it must cite (in backticks) at least one existing file under
tests/, .github/workflows/, scripts/, tools/stress/ or CMakeLists.txt, and quote
a name that is a whole Catch2 TEST_CASE, a workflow step "name:" or a ctest
add_test name (without its ${...} suffix) in one of the files it cites; when a
cited file does not exist or a quoted name is shorter than 8 characters or not
found; when a PARTIAL or MANUAL row has no manual check or names one without a
"### M<n>" section; when a manual section is used by no row; and when anything
in the file, in any case, says "measured" or "verified in Live" (nothing has
been run in Live, and the project keeps MEASURED for hardware data).

Not checked: whether the manual steps are right (only running them in Live can
tell)."""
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
TEST_ROOTS = ("tests/", ".github/workflows/", "scripts/", "tools/stress/", "CMakeLists.txt")
MIN_NAME = 8
RESULTS_BEGIN = "<!-- results:begin -->"
RESULTS_END = "<!-- results:end -->"
FORBIDDEN = [(re.compile(r"\bmeasured\b", re.I), "says 'measured'"),
             (re.compile(r"\bverified\s+in\s+live\b", re.I), "says 'verified in Live'")]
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


def named_tests(text):
    """Names a row may quote from a file: Catch2 TEST_CASEs, workflow step
    names and ctest add_test names (a ${...} suffix cut off)."""
    names = set(re.findall(r'TEST_CASE\s*\(\s*"((?:[^"\\]|\\.)*)"', text))
    for n in re.findall(r"^\s*-?\s*name:\s*(.+?)\s*$", text, flags=re.M):
        names.add(n.strip("\"'"))
    for n in re.findall(r"add_test\s*\(\s*NAME\s+(\S+)", text):
        names.add(n.split("${", 1)[0])
    return names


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

        paths = [t for t in re.findall(r"`([^`]+)`", evidence) if is_path(t)]
        names = re.findall(r'"([^"]+)"', evidence)
        known, test_files = set(), 0
        for p in paths:
            f = root / p
            if not f.is_file():
                out.append(f"{where}: cited file {p} does not exist")
                continue
            if p.startswith(TEST_ROOTS):
                test_files += 1
                known |= named_tests(f.read_text(encoding="utf-8"))
        good = 0
        for name in names:
            if len(name) < MIN_NAME:
                out.append(f"{where}: quoted name \"{name}\" is too short to name a test")
            elif name not in known:
                out.append(f"{where}: \"{name}\" is not a TEST_CASE, workflow step or add_test name in the test files the row cites")
            else:
                good += 1
        if status in ("VERIFIED", "PARTIAL") and not (test_files and good):
            out.append(f"{where}: {status} without naming a test (a cited test file and a quoted test or step name in it)")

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
    for n, phrase, what in forbidden(checklist_text):
        out.append(f"line {n}: {what}: {phrase}")
    return out


def forbidden(text):
    """[(line, phrase, what)] for each banned phrase in the text, also when its
    words are split across lines. The owner's Results section (between the
    results markers, if present) is skipped: it holds free-form notes."""
    if text.count(RESULTS_BEGIN) == 1 and text.count(RESULTS_END) == 1:
        head, rest = text.split(RESULTS_BEGIN, 1)
        results, tail = rest.split(RESULTS_END, 1)
        # Keep line numbers: blank the section but keep its line breaks.
        text = head + re.sub(r"[^\n]", " ", RESULTS_BEGIN + results + RESULTS_END) + tail
    found = []
    for pattern, what in FORBIDDEN:
        for m in pattern.finditer(text):
            found.append((text.count("\n", 0, m.start()) + 1, " ".join(m.group(0).split()), what))
    return sorted(found)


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
    '| Plays | sound | PARTIAL | `tests/unit/test_dsp_core.cpp` "Engine plays 6 voices and steals the oldest for a 7th" | M1 |',
    "| Knobs | knobs | MANUAL | — | M2 |",
    '| Extra | — | VERIFIED | `.github/workflows/ci.yml` step "Render smoke test" | — |',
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
        ("verified without a test", swap(2, '`.github/workflows/ci.yml` step "Render smoke test"', "by hand"), None, "without naming a test"),
        ("verified with a path only", swap(2, ' step "Render smoke test"', ""), None, "without naming a test"),
        ("verified from a non-test file", swap(2, '`.github/workflows/ci.yml` step "Render smoke test"', '`README.md` "Nocturne"'), None, "without naming a test"),
        ("one-letter name", swap(2, '"Render smoke test"', '"R"'), None, "too short"),
        ("part of a test name", swap(0, "steals the oldest for a 7th", "steals"), None, "not a TEST_CASE"),
        ("unknown test name", swap(0, "Engine plays 6 voices and steals the oldest for a 7th", "No such test at all"), None, "not a TEST_CASE"),
        ("missing file", swap(0, "tests/unit/test_dsp_core.cpp", "tests/unit/nope.cpp"), None, "does not exist"),
        ("partial without manual", swap(0, "| M1 |", "| — |"), None, "without a manual check"),
        ("manual without section", swap(1, "M2", "M9"), None, "has no '### M9 ·' section"),
        ("unused section", None, TOY_SECTIONS + ["### M3 · Spare"], "M3 is used by no row"),
        ("measured claim", swap(1, "| — | M2 |", "| MEASURED in Live | M2 |"), None, "'measured'"),
        ("lowercase measured", swap(1, "| Knobs |", "| Knobs (measured) |"), None, "'measured'"),
        ("verified in Live", swap(1, "| Knobs |", "| Knobs (verified in Live 12.1) |"), None, "'verified in Live'"),
        ("verified in Live in prose", None, TOY_SECTIONS + ["All of this was Verified in  Live."], "'verified in Live'"),
        ("verified in Live across lines", None, TOY_SECTIONS + ["Everything was verified in", "Live 12.1."], "'verified in Live'"),
        ("measured outside results", None, TOY_SECTIONS + [RESULTS_BEGIN, "| ok |", RESULTS_END, "CPU measured at 12 %."], "'measured'"),
    ],
)
def test_checker_catches(fault, rows, sections, expect):
    found = problems(toy(rows, sections), TOY_ITEMS)
    assert any(expect in p for p in found), f"{fault}: not caught, got {found}"


def test_test_case_outside_the_test_roots_does_not_count(tmp_path):
    # A real TEST_CASE line, but in a file outside tests/, workflows, scripts,
    # tools/stress and CMakeLists.txt (say, a doc quoting one): no evidence.
    (tmp_path / "docs").mkdir()
    (tmp_path / "docs" / "notes.cpp").write_text('TEST_CASE ("A quoted test case name")\n', encoding="utf-8")
    (tmp_path / "tests").mkdir()
    (tmp_path / "tests" / "real.cpp").write_text('TEST_CASE ("A quoted test case name")\n', encoding="utf-8")
    row = '| Quoted | — | VERIFIED | `{}` "A quoted test case name" | — |'
    rows, items = [TOY_ROWS[1]], ["knobs"]  # no row that needs the real repository
    assert problems(toy(rows + [row.format("tests/real.cpp")], TOY_SECTIONS[1:]), items, root=tmp_path) == []
    found = problems(toy(rows + [row.format("docs/notes.cpp")], TOY_SECTIONS[1:]), items, root=tmp_path)
    assert any("(Quoted)" in p and "without naming a test" in p for p in found), found


def test_results_section_is_free_text():
    notes = [RESULTS_BEGIN, "| 2027-01-02 | 12.1 | 15.2 | VST3 | abc | M16 | PASS | measured CPU 12 %, verified in Live |", RESULTS_END]
    assert problems(toy(sections=TOY_SECTIONS + notes), TOY_ITEMS) == []


def test_plan_parser_refuses_a_reworded_section():
    with pytest.raises(AssertionError, match="expected words"):
        plan_items("## 17. Ableton Live verification\nCheck: a, b.\n## 18. Loop\n")
