# SPDX-License-Identifier: AGPL-3.0-only
"""PARAMETER_MATRIX.csv covers every plug-in parameter (#195).

Not an audio test: it lives here because this is the Python suite CI already
runs (working directory tools/analysis, no extra dependencies). The plug-in
IDs come from the kParams table of src/state/ParameterSchema.h; the aliases
come from the "ID differences" section of docs/specs/PARAMETER_MAPPING.md
(`plugin_id`↔`matrix_id`), parsed rather than copied here.

The checks fail when
- a kParams ID has no matrix row, under its own ID or its documented alias;
- a matrix row names a plug-in ID that does not exist, unless the row is not
  implemented yet (Implementation Status NOT_STARTED) or is a hardware-level
  row whose Test ID names the plug-in IDs that implement it ("plug-in IDs
  a + b"), and those IDs exist;
- an alias names a plug-in ID that does not exist, or a matrix ID appears twice;
- a line of the CSV does not end in CRLF, or a row does not have 23 columns.

Not checked: ranges, defaults and the other columns' contents."""
import csv
import io
import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
SCHEMA = ROOT / "src" / "state" / "ParameterSchema.h"
MATRIX = ROOT / "docs" / "specs" / "PARAMETER_MATRIX.csv"
MAPPING = ROOT / "docs" / "specs" / "PARAMETER_MAPPING.md"

COLUMNS = 23
ALIAS_SECTION = "## ID differences"
NOT_STARTED = "NOT_STARTED"


def strip_comments(code):
    code = re.sub(r"/\*.*?\*/", "", code, flags=re.S)
    return re.sub(r"//[^\n]*", "", code)


def schema_ids(schema_text):
    """The plug-in IDs of kParams, in table order."""
    code = strip_comments(schema_text)
    pids = dict(re.findall(r'inline constexpr const char\* (\w+) = "([a-z0-9_]+)";', code))
    table = re.search(r"kParams\[\] = \{(.*?)\n\};", code, flags=re.S)
    assert table, "kParams table not found in ParameterSchema.h"
    names = re.findall(r"\{\s*pid::(\w+)\s*,", table.group(1))
    # Guard against the regex silently skipping an entry it cannot read.
    assert len(names) == len(re.findall(r"\{\s*pid::", table.group(1))), "an entry of kParams was not parsed"
    missing = [n for n in names if n not in pids]
    assert not missing, f"pid constants not found: {missing}"
    return [pids[n] for n in names]


def aliases(mapping_text):
    """{plug-in ID: matrix ID} from the ID differences section."""
    assert mapping_text.count(ALIAS_SECTION) == 1, "ID differences section missing or repeated"
    body = mapping_text.split(ALIAS_SECTION, 1)[1]
    body = re.split(r"^## ", body, maxsplit=1, flags=re.M)[0]  # stop at the next section
    pairs = re.findall(r"`([a-z0-9_]+)`\s*↔\s*`([a-z0-9_]+)`", body)
    out = {}
    for plugin_id, matrix_id in pairs:
        assert plugin_id not in out, f"alias for {plugin_id} listed twice"
        out[plugin_id] = matrix_id
    return out


def format_problems(data):
    """Line endings and column counts of the raw CSV bytes, as messages."""
    out = []
    if not data.endswith(b"\r\n"):
        out.append("the file does not end in CRLF")
    # The piece after the last LF is empty for a well-formed file (checked above).
    for n, line in enumerate(data.split(b"\n")[:-1], 1):
        if not line.endswith(b"\r"):
            out.append(f"line {n}: LF without CR")
        if b"\r" in line[:-1]:
            out.append(f"line {n}: CR without LF")
    rows = list(csv.reader(io.StringIO(data.decode("utf-8"), newline="")))
    for n, row in enumerate(rows, 1):
        if len(row) != COLUMNS:
            out.append(f"row {n} ({row[0] if row else ''}): {len(row)} columns, not {COLUMNS}")
    return out


def named_plugin_ids(test_id):
    """The plug-in IDs a row's Test ID names after "plug-in ID(s)"."""
    m = re.search(r"plug-in IDs? ([^;]+)", test_id)
    return re.findall(r"\b[a-z][a-z0-9]*_[a-z0-9_]+\b", m.group(1)) if m else []


def coverage_problems(data, ids, alias):
    """Every way the matrix and the schema disagree about which IDs exist."""
    rows = list(csv.reader(io.StringIO(data.decode("utf-8"), newline="")))
    header, body = rows[0], rows[1:]
    col = {name: header.index(name) for name in ("Parameter ID", "Implementation Status", "Test ID")}
    out, matrix = [], {}
    for row in body:
        if len(row) != len(header):
            continue  # reported by format_problems
        mid = row[col["Parameter ID"]]
        if mid in matrix:
            out.append(f"matrix ID {mid} appears twice")
        matrix[mid] = row
    known = set(ids)
    for plugin_id, matrix_id in alias.items():
        if plugin_id not in known:
            out.append(f"alias {plugin_id}↔{matrix_id}: no plug-in ID {plugin_id}")
    for plugin_id in ids:
        if plugin_id not in matrix and alias.get(plugin_id) not in matrix:
            via = f" or its alias {alias[plugin_id]}" if plugin_id in alias else ""
            out.append(f"plug-in ID {plugin_id} has no matrix row under its own ID{via}")
    aliased = set(alias.values())
    for mid, row in matrix.items():
        if mid in known or mid in aliased or row[col["Implementation Status"]] == NOT_STARTED:
            continue
        named = named_plugin_ids(row[col["Test ID"]])
        if not named:
            out.append(f"matrix ID {mid} is not a plug-in ID or a documented alias")
        for plugin_id in named:
            if plugin_id not in known:
                out.append(f"matrix ID {mid} names unknown plug-in ID {plugin_id}")
    return out


@pytest.fixture(scope="module")
def ids():
    return schema_ids(SCHEMA.read_text(encoding="utf-8"))


@pytest.fixture(scope="module")
def alias():
    return aliases(MAPPING.read_text(encoding="utf-8"))


def test_parsers_read_the_real_files(ids, alias):
    # 94 kParams entries and 11 aliases when this test was written; IDs are
    # only ever appended. A regex that stopped early would show here.
    assert len(ids) >= 94 and len(set(ids)) == len(ids)
    assert len(alias) >= 11 and alias["osc1_level"] == "mix_osc1"


def test_matrix_format():
    found = format_problems(MATRIX.read_bytes())
    assert not found, "PARAMETER_MATRIX.csv format:\n" + "\n".join(found)


def test_matrix_covers_every_plugin_parameter(ids, alias):
    found = coverage_problems(MATRIX.read_bytes(), ids, alias)
    assert not found, "PARAMETER_MATRIX.csv is out of step with the schema:\n" + "\n".join(found)


# The checks themselves can fail: small synthetic files with one fault each.
TOY_HEADER = ["Parameter ID"] + [f"c{i}" for i in range(2, 21)] + ["Implementation Status", "Test ID", "GitHub Issue"]
assert len(TOY_HEADER) == COLUMNS


def toy_row(mid, status="IMPLEMENTED_BASELINE", test_id=""):
    return [mid] + [""] * 19 + [status, test_id, ""]


TOY_ROWS = [
    toy_row("a_knob"),
    toy_row("mix_b"),  # alias of the plug-in ID b_level
    toy_row("c_chord", test_id="[c] tests; plug-in IDs c_size + c_note1..2"),
    toy_row("d_later", status=NOT_STARTED),
    toy_row("c_size"),
    toy_row("c_note1"),
    toy_row("c_note2"),
]
TOY_IDS = ["a_knob", "b_level", "c_size", "c_note1", "c_note2"]
TOY_ALIAS = {"b_level": "mix_b"}


def toy_csv(rows=None, eol="\r\n"):
    buf = io.StringIO()
    csv.writer(buf, lineterminator=eol).writerows([TOY_HEADER] + (TOY_ROWS if rows is None else rows))
    return buf.getvalue().encode("utf-8")


def test_toy_matrix_passes():
    data = toy_csv()
    assert format_problems(data) == []
    assert coverage_problems(data, TOY_IDS, TOY_ALIAS) == []


@pytest.mark.parametrize(
    "fault, data, ids, alias, expect",
    [
        ("missing row", toy_csv(TOY_ROWS[1:]), TOY_IDS, TOY_ALIAS, "a_knob has no matrix row"),
        ("alias removed", toy_csv(), TOY_IDS, {}, "b_level has no matrix row"),
        ("matrix ID not in the alias list", toy_csv(), TOY_IDS, {}, "matrix ID mix_b is not a plug-in ID"),
        ("parameter added to the schema", toy_csv(), TOY_IDS + ["e_new"], TOY_ALIAS, "e_new has no matrix row"),
        ("unknown implemented ID", toy_csv(TOY_ROWS + [toy_row("z_gone")]), TOY_IDS, TOY_ALIAS, "z_gone is not a plug-in ID"),
        ("row names an unknown ID", toy_csv(TOY_ROWS[:2] + [toy_row("c_chord", test_id="plug-in IDs c_size + c_nope")] + TOY_ROWS[3:]),
         TOY_IDS, TOY_ALIAS, "names unknown plug-in ID c_nope"),
        ("stale alias", toy_csv(), TOY_IDS, {**TOY_ALIAS, "q_old": "mix_q"}, "no plug-in ID q_old"),
        ("duplicate row", toy_csv(TOY_ROWS + TOY_ROWS[:1]), TOY_IDS, TOY_ALIAS, "a_knob appears twice"),
    ],
)
def test_coverage_check_catches(fault, data, ids, alias, expect):
    found = coverage_problems(data, ids, alias)
    assert any(expect in p for p in found), f"{fault}: not caught, got {found}"


def test_coverage_check_skips_not_started_rows_only():
    started = [toy_row("d_later")] + TOY_ROWS[:3]
    assert any("d_later" in p for p in coverage_problems(toy_csv(started), TOY_IDS, TOY_ALIAS))


@pytest.mark.parametrize(
    "fault, data, expect",
    [
        ("LF line", toy_csv().replace(b"\r\n", b"\n", 1), "LF without CR"),
        ("LF file", toy_csv(eol="\n"), "LF without CR"),
        ("no final CRLF", toy_csv()[:-2], "does not end in CRLF"),
        ("lone CR", toy_csv().replace(b"\r\n", b"\r", 1), "CR without LF"),
        ("24 columns", toy_csv(TOY_ROWS[:1] + [toy_row("mix_b") + ["extra"]] + TOY_ROWS[2:]), "24 columns"),
        ("22 columns", toy_csv([toy_row("a_knob")[:-1]] + TOY_ROWS[1:]), "22 columns"),
    ],
)
def test_format_check_catches(fault, data, expect):
    found = format_problems(data)
    assert any(expect in p for p in found), f"{fault}: not caught, got {found}"


def test_alias_parser_reads_only_its_section():
    text = (
        "## Mapping table\n\n`x_level`↔`mix_x` is an example outside the section.\n\n"
        f"{ALIAS_SECTION} (permanent IDs are kept)\n\nDifferences: `a_level`↔`mix_a`, `b_amount`↔`b_amt`.\n\n"
        "## Compatibility\n\n`y_level`↔`mix_y`\n"
    )
    assert aliases(text) == {"a_level": "mix_a", "b_amount": "b_amt"}


def test_schema_parser_refuses_an_unreadable_entry():
    schema_text = (
        'inline constexpr const char* a = "a_param";\n'
        "inline constexpr ParamSpec kParams[] = {\n"
        "    { pid::a, \"A\", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (a) },\n"
        "    { pid::ns::a, \"A\", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (a) },\n"
        "};\n"
    )
    assert schema_ids(schema_text.replace("pid::ns::a", "pid::a")) == ["a_param", "a_param"]
    with pytest.raises(AssertionError, match="not parsed"):
        schema_ids(schema_text)
