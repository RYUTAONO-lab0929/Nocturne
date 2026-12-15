# SPDX-License-Identifier: AGPL-3.0-only
"""PARAMETER_MATRIX.csv covers every plug-in parameter (#195).

Not an audio test: it lives here because this is the Python suite CI already
runs (working directory tools/analysis, no extra dependencies). The plug-in
IDs come from the kParams table of src/state/ParameterSchema.h; the aliases
come from the "ID differences" section of docs/specs/PARAMETER_MAPPING.md
(`plugin_id`↔`matrix_id`), parsed rather than copied here.

The checks fail when
- a kParams ID has no matrix row, under its own ID or its documented alias,
  or has both (its own row and an alias row);
- a row that is a kParams ID (own ID or alias) is marked NOT_STARTED;
- a matrix row is not a plug-in ID or alias, unless it is not implemented yet
  (Implementation Status NOT_STARTED) or is a group row: its Test ID names
  the plug-in IDs that implement it ("plug-in IDs x_size + x_note1..6"), every
  named ID starts with the row's own ID + "_" and exists. "x_note1..6" stands
  for x_note1 to x_note6, each checked;
- a row is program data kept outside the parameters (STATE_DATA, e.g. the
  step sequence in the SEQUENCE state element) but: is not in STATE_DATA and
  in the "State data" section of PARAMETER_MAPPING.md alike, names a state
  field (element and key) the state code does not write, has no matrix row,
  is marked NOT_STARTED, or is also a plug-in ID or alias. Only these rows
  are exempt from being a plug-in ID;
- an alias names a plug-in ID that does not exist, or a matrix ID appears twice;
- an Evidence Status does not start with an allowed tag (CLAUDE.md), or says
  MEASURED (no MEASURED data exists yet);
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
PROCESSOR = ROOT / "src" / "plugin" / "PluginProcessor.cpp"
# The text format of each state element's data, where its keys are defined.
STATE_KEY_SOURCES = {
    "SEQUENCE": ROOT / "src" / "state" / "SequenceFormat.h",
    "MPE": ROOT / "src" / "midi" / "Mpe.h",  # the MPE settings' attributes (#58)
    "MIDI": ROOT / "src" / "midi" / "MidiSettings.h",  # MIDI Channel and Param Rcv (#193)
}
STATE_DATA_SECTION = "## State data (not parameters)"
# Matrix rows that are program data stored outside the APVTS: matrix ID ->
# (state element, key in its data). Listed here and in PARAMETER_MAPPING.md;
# both must agree, and each field must exist in the state code (#49).
STATE_DATA = {
    "seq_length": ("SEQUENCE", "seq_length"),
    "seq_step_notes": ("SEQUENCE", "seq_step"),
    "seq_step_vel": ("SEQUENCE", "seq_step"),
    # MPE (#58): global settings saved with the session, not parameters.
    "g_mpe_enable": ("MPE", "on"),
    "g_mpe_master_pb": ("MPE", "master_bend_range"),
    "g_mpe_voice_pb": ("MPE", "note_bend_range"),
    "g_mpe_y_dest": ("MPE", "y_axis"),
    "g_mpe_y_mode": ("MPE", "y_mode"),
    # MIDI Channel and Param Rcv (#193): global settings saved with the session, not parameters.
    "g_midi_channel": ("MIDI", "channel"),
    "g_param_rcv": ("MIDI", "param_rcv"),
}

COLUMNS = 23
ALIAS_SECTION = "## ID differences"
NOT_STARTED = "NOT_STARTED"
# CLAUDE.md's tags without MEASURED: no MEASURED data exists yet (CLAUDE.md).
TAGS = ("DOCUMENTED", "INFERRED", "UNVERIFIED", "UNSUPPORTED")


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


def state_data(mapping_text):
    """{matrix ID: (element, key)} from the State data section:
    `matrix_id`⇒`ELEMENT.key`."""
    assert mapping_text.count(STATE_DATA_SECTION) == 1, "State data section missing or repeated"
    body = mapping_text.split(STATE_DATA_SECTION, 1)[1]
    body = re.split(r"^## ", body, maxsplit=1, flags=re.M)[0]
    out = {}
    for mid, element, key in re.findall(r"`([a-z0-9_]+)`\s*⇒\s*`([A-Z][A-Z0-9_]*)\.([a-z0-9_]+)`", body):
        assert mid not in out, f"state data row {mid} listed twice"
        out[mid] = (element, key)
    return out


def state_fields(processor_text, key_sources):
    """{(element, key)}: elements the processor both writes (ValueTree x ("E"))
    and reads (getChildByName ("E")), with the string keys of their format."""
    code = strip_comments(processor_text)
    written = set(re.findall(r'ValueTree \w+ \("([A-Z][A-Z0-9_]*)"\)', code))
    read = set(re.findall(r'getChildByName \("([A-Z][A-Z0-9_]*)"\)', code))
    out = set()
    for element, source_text in key_sources.items():
        if element in written and element in read:
            keys = re.findall(r'inline constexpr std::string_view \w+ = "([a-z0-9_]+)";', strip_comments(source_text))
            out |= {(element, k) for k in keys}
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
    """The plug-in IDs a row's Test ID names after "plug-in ID(s)", with
    "x_note1..6" expanded to x_note1 ... x_note6."""
    m = re.search(r"plug-in IDs? ([^;]+)", test_id)
    if not m:
        return []

    def expand(r):
        first, last = int(r.group(2)), int(r.group(3))
        assert first <= last, f"empty range {r.group(0)} in Test ID {test_id!r}"
        return " ".join(f"{r.group(1)}{i}" for i in range(first, last + 1))

    text = re.sub(r"\b([a-z][a-z0-9_]*?)(\d+)\.\.(\d+)\b", expand, m.group(1))
    return re.findall(r"\b[a-z][a-z0-9]*_[a-z0-9_]+\b", text)


def coverage_problems(data, ids, alias, state=None, fields=frozenset()):
    """Every way the matrix and the schema disagree about which IDs exist."""
    rows = list(csv.reader(io.StringIO(data.decode("utf-8"), newline="")))
    header, body = rows[0], rows[1:]
    names = ("Parameter ID", "Evidence Status", "Implementation Status", "Test ID")
    missing = [name for name in names if name not in header]
    assert not missing, f"PARAMETER_MATRIX.csv header lacks {missing}"
    col = {name: header.index(name) for name in names}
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
        if plugin_id in matrix and alias.get(plugin_id) in matrix:
            out.append(f"plug-in ID {plugin_id} has its own row and an alias row {alias[plugin_id]}")
    aliased = {m for p, m in alias.items() if p in known}
    state = state or {}
    exempt = set()
    for mid, (element, key) in state.items():
        row = matrix.get(mid)
        if row is None:
            out.append(f"state data row {mid} has no matrix row")
        elif mid in known or mid in aliased:
            out.append(f"state data row {mid} is a plug-in parameter, not state data")
        elif (element, key) not in fields:
            out.append(f"state data row {mid} names state field {element}.{key}, which the state code does not have")
        elif row[col["Implementation Status"]] == NOT_STARTED:
            out.append(f"state data row {mid} is marked {NOT_STARTED}")
        else:
            exempt.add(mid)
    for mid, row in matrix.items():
        evidence = row[col["Evidence Status"]]
        if not evidence.split(" ", 1)[0] in TAGS:
            out.append(f"matrix ID {mid}: Evidence Status {evidence!r} does not start with one of {TAGS}")
        if re.search(r"\bMEASURED\b", evidence):
            out.append(f"matrix ID {mid}: Evidence Status says MEASURED, but no MEASURED data exists yet")
        not_started = row[col["Implementation Status"]] == NOT_STARTED
        if mid in known or mid in aliased:
            if not_started:
                out.append(f"matrix ID {mid} is a plug-in parameter but marked {NOT_STARTED}")
            continue
        if not_started or mid in exempt:
            continue
        named = named_plugin_ids(row[col["Test ID"]])
        if not named:
            out.append(f"matrix ID {mid} is not a plug-in ID or a documented alias")
        for plugin_id in named:
            if not plugin_id.startswith(mid + "_"):
                out.append(f"matrix ID {mid} names plug-in ID {plugin_id}, which is not one of its own ({mid}_...)")
            elif plugin_id not in known:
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
    assert len(alias) >= 11 and alias.get("osc1_level") == "mix_osc1", alias


def test_matrix_format():
    found = format_problems(MATRIX.read_bytes())
    assert not found, "PARAMETER_MATRIX.csv format:\n" + "\n".join(found)


@pytest.fixture(scope="module")
def state():
    listed = state_data(MAPPING.read_text(encoding="utf-8"))
    assert listed == STATE_DATA, "PARAMETER_MAPPING.md State data section and STATE_DATA disagree"
    return listed


@pytest.fixture(scope="module")
def fields():
    sources = {e: p.read_text(encoding="utf-8") for e, p in STATE_KEY_SOURCES.items()}
    return state_fields(PROCESSOR.read_text(encoding="utf-8"), sources)


def test_state_fields_read_the_real_files(fields):
    assert {("SEQUENCE", "seq_length"), ("SEQUENCE", "seq_step")} <= fields, fields
    assert {("MPE", "on"), ("MPE", "note_bend_range"), ("MPE", "y_mode")} <= fields, fields


def test_matrix_covers_every_plugin_parameter(ids, alias, state, fields):
    found = coverage_problems(MATRIX.read_bytes(), ids, alias, state, fields)
    assert not found, "PARAMETER_MATRIX.csv is out of step with the schema:\n" + "\n".join(found)


# The checks themselves can fail: small synthetic files with one fault each.
TOY_HEADER = (["Parameter ID"] + [f"c{i}" for i in range(2, 20)]
              + ["Evidence Status", "Implementation Status", "Test ID", "GitHub Issue"])
assert len(TOY_HEADER) == COLUMNS


def toy_row(mid, status="IMPLEMENTED_BASELINE", test_id="", evidence="DOCUMENTED"):
    return [mid] + [""] * 18 + [evidence, status, test_id, ""]


TOY_ROWS = [
    toy_row("a_knob"),
    toy_row("mix_b"),  # alias of the plug-in ID b_level
    toy_row("c_chord", test_id="[c] tests; plug-in IDs c_chord_size + c_chord_note1..2"),
    toy_row("d_later", status=NOT_STARTED),
    toy_row("c_chord_size"),
    toy_row("c_chord_note1"),
    toy_row("c_chord_note2"),
]
TOY_IDS = ["a_knob", "b_level", "c_chord_size", "c_chord_note1", "c_chord_note2"]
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
        ("row names an unknown ID", toy_csv(TOY_ROWS[:2] + [toy_row("c_chord", test_id="plug-in IDs c_chord_size + c_chord_nope")] + TOY_ROWS[3:]),
         TOY_IDS, TOY_ALIAS, "names unknown plug-in ID c_chord_nope"),
        ("range past the last ID", toy_csv(TOY_ROWS[:2] + [toy_row("c_chord", test_id="plug-in IDs c_chord_note1..3")] + TOY_ROWS[3:]),
         TOY_IDS, TOY_ALIAS, "names unknown plug-in ID c_chord_note3"),
        ("made-up row citing a real ID", toy_csv(TOY_ROWS + [toy_row("bogus", test_id="plug-in ID a_knob")]),
         TOY_IDS, TOY_ALIAS, "names plug-in ID a_knob, which is not one of its own"),
        ("own row and alias row", toy_csv(TOY_ROWS + [toy_row("b_level")]), TOY_IDS, TOY_ALIAS,
         "b_level has its own row and an alias row mix_b"),
        ("plug-in ID marked not started", toy_csv([toy_row("a_knob", status=NOT_STARTED)] + TOY_ROWS[1:]),
         TOY_IDS, TOY_ALIAS, "a_knob is a plug-in parameter but marked NOT_STARTED"),
        ("alias marked not started", toy_csv(TOY_ROWS[:1] + [toy_row("mix_b", status=NOT_STARTED)] + TOY_ROWS[2:]),
         TOY_IDS, TOY_ALIAS, "mix_b is a plug-in parameter but marked NOT_STARTED"),
        ("unknown evidence tag", toy_csv([toy_row("a_knob", evidence="GUESSED")] + TOY_ROWS[1:]), TOY_IDS, TOY_ALIAS,
         "does not start with one of"),
        ("MEASURED evidence", toy_csv([toy_row("a_knob", evidence="MEASURED")] + TOY_ROWS[1:]), TOY_IDS, TOY_ALIAS,
         "says MEASURED"),
        ("MEASURED after a tag", toy_csv([toy_row("a_knob", evidence="INFERRED (MEASURED later)")] + TOY_ROWS[1:]),
         TOY_IDS, TOY_ALIAS, "says MEASURED"),
        ("stale alias", toy_csv(), TOY_IDS, {**TOY_ALIAS, "q_old": "mix_q"}, "no plug-in ID q_old"),
        ("duplicate row", toy_csv(TOY_ROWS + TOY_ROWS[:1]), TOY_IDS, TOY_ALIAS, "a_knob appears twice"),
    ],
)
def test_coverage_check_catches(fault, data, ids, alias, expect):
    found = coverage_problems(data, ids, alias)
    assert any(expect in p for p in found), f"{fault}: not caught, got {found}"


def test_named_plugin_ids_expands_ranges():
    assert named_plugin_ids("[c] tests; plug-in IDs x_size + x_note1..3; more") == ["x_size", "x_note1", "x_note2", "x_note3"]
    assert named_plugin_ids("plug-in chord tests") == []


def test_coverage_check_skips_not_started_rows_only():
    started = [toy_row("d_later")] + TOY_ROWS[:3]
    assert any("d_later" in p for p in coverage_problems(toy_csv(started), TOY_IDS, TOY_ALIAS))


def test_coverage_check_refuses_not_started_plugin_rows():
    # The exemption works one way only: a row that is a plug-in ID is implemented.
    rows = [toy_row("a_knob", status=NOT_STARTED)] + TOY_ROWS[1:]
    assert coverage_problems(toy_csv(rows), TOY_IDS, TOY_ALIAS) == [
        "matrix ID a_knob is a plug-in parameter but marked NOT_STARTED"
    ]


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


# State data rows: the exemption is narrow, named and checked.
TOY_STATE = {"g_data": ("BLOB", "g_key")}
TOY_FIELDS = {("BLOB", "g_key")}
TOY_STATE_ROWS = TOY_ROWS + [toy_row("g_data", status="PARTIAL")]


def test_toy_state_data_row_passes():
    assert coverage_problems(toy_csv(TOY_STATE_ROWS), TOY_IDS, TOY_ALIAS, TOY_STATE, TOY_FIELDS) == []


@pytest.mark.parametrize(
    "fault, rows, state, fields, expect",
    [
        ("made-up row not listed", TOY_STATE_ROWS + [toy_row("h_blob")], TOY_STATE, TOY_FIELDS, "h_blob is not a plug-in ID"),
        ("state row not listed", TOY_STATE_ROWS, {}, TOY_FIELDS, "g_data is not a plug-in ID"),
        ("unknown field", TOY_STATE_ROWS, {"g_data": ("BLOB", "nope")}, TOY_FIELDS, "names state field BLOB.nope"),
        ("unknown element", TOY_STATE_ROWS, {"g_data": ("OTHER", "g_key")}, TOY_FIELDS, "names state field OTHER.g_key"),
        ("no field in the code", TOY_STATE_ROWS, TOY_STATE, set(), "names state field BLOB.g_key"),
        ("listed row missing", TOY_ROWS, TOY_STATE, TOY_FIELDS, "state data row g_data has no matrix row"),
        ("listed row not started", TOY_ROWS + [toy_row("g_data", status=NOT_STARTED)], TOY_STATE, TOY_FIELDS,
         "state data row g_data is marked NOT_STARTED"),
        ("plug-in ID listed as state", TOY_STATE_ROWS, {**TOY_STATE, "a_knob": ("BLOB", "g_key")}, TOY_FIELDS,
         "a_knob is a plug-in parameter, not state data"),
        ("alias listed as state", TOY_STATE_ROWS, {**TOY_STATE, "mix_b": ("BLOB", "g_key")}, TOY_FIELDS,
         "mix_b is a plug-in parameter, not state data"),
    ],
)
def test_state_data_check_catches(fault, rows, state, fields, expect):
    found = coverage_problems(toy_csv(rows), TOY_IDS, TOY_ALIAS, state, fields)
    assert any(expect in p for p in found), f"{fault}: not caught, got {found}"


def test_state_data_parser_reads_only_its_section():
    text = (
        "## Mapping table\n\n`x_data`⇒`BLOB.x` outside.\n\n"
        f"{STATE_DATA_SECTION}\n\n- `a_data`⇒`BLOB.a_key` and `b_data` ⇒ `BLOB.b_key`\n\n"
        "## Later\n\n`y_data`⇒`BLOB.y`\n"
    )
    assert state_data(text) == {"a_data": ("BLOB", "a_key"), "b_data": ("BLOB", "b_key")}


def test_state_fields_need_an_element_written_and_read():
    keys = {"BLOB": 'inline constexpr std::string_view kK = "g_key";\n// inline constexpr std::string_view kX = "gone";\n'}
    both = 'juce::ValueTree t ("BLOB");\nx->getChildByName ("BLOB");\n'
    assert state_fields(both, keys) == {("BLOB", "g_key")}
    assert state_fields('juce::ValueTree t ("BLOB");\n', keys) == set()  # never read back
    assert state_fields('x->getChildByName ("BLOB");\n', keys) == set()  # never written
    assert state_fields('// juce::ValueTree t ("BLOB");\nx->getChildByName ("BLOB");\n', keys) == set()


def test_a_rejected_state_data_listing_exempts_nothing():
    # A listing that fails a check gives no exemption: the row is also reported
    # as not being a plug-in ID.
    for state, fields in (({"g_data": ("BLOB", "nope")}, TOY_FIELDS), (TOY_STATE, set())):
        found = coverage_problems(toy_csv(TOY_STATE_ROWS), TOY_IDS, TOY_ALIAS, state, fields)
        assert "matrix ID g_data is not a plug-in ID or a documented alias" in found, found
