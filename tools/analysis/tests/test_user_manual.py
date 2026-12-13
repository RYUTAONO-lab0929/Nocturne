# SPDX-License-Identifier: AGPL-3.0-only
"""The user manual documents every plug-in parameter (NOC-REL-004, #69).

Not an audio test: it lives here because this is the Python suite CI already
runs (working directory tools/analysis, no extra dependencies). The source of
truth is the parameter table in src/state/ParameterSchema.h (kParams) and the
GUI grouping in src/gui/PanelSections.h. Between the controls markers of
docs/manual/USER_MANUAL.md every control has one table row

    | Caption | `param_id` | range | default | Yes/No | hardware MIDI |

under a "### <panel section>" heading, and one description bullet
"- **Caption** (`param_id`) ...". The checks fail when a parameter is missing,
documented twice, unknown (renamed or removed), filed under the wrong section,
given the wrong caption, range, choice list or automation flag, or left
without a description. Choice lists are compared in order, because the index
is what a host automates and a session stores.

Not checked: the Default and HW CC / NRPN columns (only that a default is
present), the display units after the min-max, and the description text.
Those were checked by hand and in review, not by this test."""
import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
SCHEMA = ROOT / "src" / "state" / "ParameterSchema.h"
PANEL = ROOT / "src" / "gui" / "PanelSections.h"
FX_CHAIN = ROOT / "src" / "dsp" / "effects" / "EffectsChain.h"
MANUAL = ROOT / "docs" / "manual" / "USER_MANUAL.md"

BEGIN = "<!-- controls:begin -->"
END = "<!-- controls:end -->"
UNLISTED_SECTION = "More"  # NocturneEditor::unlistedSectionTitle
CHOICES = "Choices: "
DASH = "–"  # en dash between minimum and maximum in the range column


def strip_comments(code):
    code = re.sub(r"/\*.*?\*/", "", code, flags=re.S)
    return re.sub(r"//[^\n]*", "", code)


def int_constants(fx_text):
    """A lookup for the `inline constexpr int` constants of EffectsChain.h that
    a schema range may name (they count fx::Type enumerators)."""
    code = strip_comments(fx_text)
    enum = re.search(r"enum class Type\s*\{(.*?)\};", code, flags=re.S)
    assert enum, "enum class Type not found in EffectsChain.h"
    values, next_value = {}, 0
    for item in (s.strip() for s in enum.group(1).split(",")):
        if not item:
            continue
        name, _, explicit = (p.strip() for p in item.partition("="))
        next_value = int(explicit) if explicit else next_value
        values["Type::" + name] = next_value
        next_value += 1
    consts = {}
    for name, expr in re.findall(r"inline constexpr int (\w+) = ([^;]+);", code):
        expr = re.sub(r"static_cast<int>\s*\((Type::\w+)\)", lambda m: str(values[m.group(1)]), expr)
        consts[name] = expr.strip()
    resolved = {}

    def resolve(name):
        """Resolved on demand: only the constants a range names are evaluated."""
        if name not in consts:
            raise AssertionError(f"unknown constant {name} in a schema range")
        if name not in resolved:
            resolved[name] = evaluate(consts[name], resolve)
        return resolved[name]

    return resolve


def evaluate(expr, lookup):
    """A small integer expression: numbers, (namespaced) constant names, + and -."""
    expr = re.sub(r"\b(?:\w+::)+(\w+)", r"\1", expr)
    expr = re.sub(r"\b[A-Za-z_]\w*\b", lambda m: str(lookup(m.group(0))), expr)
    assert re.fullmatch(r"[\d\s+\-.]+", expr), f"cannot evaluate range expression {expr!r}"
    total = 0.0
    for sign, number in re.findall(r"([+-]?)\s*([\d.]+)", expr):
        total += -float(number) if sign == "-" else float(number)
    return total


def parse_schema(schema_text, fx_text):
    """{id: {name, min, max, kind, choices, automatable}} in kParams order."""
    code = strip_comments(schema_text)
    pids = dict(re.findall(r'inline constexpr const char\* (\w+) = "([a-z0-9_]+)";', code))
    arrays = {
        name: re.findall(r'"([^"]*)"', body)
        for name, body in re.findall(r"inline constexpr const char\* (\w+)\[\] = \{(.*?)\};", code, flags=re.S)
    }
    table = re.search(r"kParams\[\] = \{(.*?)\n\};", code, flags=re.S)
    assert table, "kParams table not found in ParameterSchema.h"
    body = table.group(1)
    entry = re.compile(
        r"\{\s*pid::(\w+),\s*\"([^\"]*)\",\s*([^,]+),\s*([^,]+),\s*Kind::(\w+),\s*(nullptr|detail::\w+),"
        r"\s*NOCTURNE_FIELD\s*\([^)]*\)\s*(?:,\s*(true|false)\s*)?\}"
    )
    found = entry.findall(body)
    # Guard against the regex silently skipping an entry it cannot read.
    assert len(found) == len(re.findall(r"\{\s*pid::", body)), "an entry of kParams was not parsed"
    lookup = int_constants(fx_text)
    params = {}
    for pid_name, name, lo, hi, kind, choices, automatable in found:
        pid = pids[pid_name]
        assert pid not in params, f"{pid} appears twice in kParams"
        spec = {
            "name": name,
            "min": evaluate(lo, lookup),
            "max": evaluate(hi, lookup),
            "kind": kind,
            "choices": None,
            "automatable": automatable != "false",
        }
        if kind == "choice":
            names = arrays[choices.split("::")[1]]
            count = int(spec["max"]) + 1
            assert count <= len(names), f"{pid}: max {spec['max']} beyond its {len(names)} names"
            spec["choices"] = names[:count]
        params[pid] = spec
    return params


def parse_panel(panel_text, schema_text):
    """[(section title, [(param id, caption), ...]), ...] in panel order."""
    code = strip_comments(panel_text)
    pids = dict(re.findall(r'inline constexpr const char\* (\w+) = "([a-z0-9_]+)";', strip_comments(schema_text)))
    body = code.split("kPanelSections", 1)[1]
    sections = []
    for m in re.finditer(r'\{\s*"(?P<title>[^"]+)",|\{\s*pid::(?P<pid>\w+),\s*"(?P<cap>[^"]+)"\s*(?:,\s*Widget::\w+\s*)?\}', body):
        if m.group("title"):
            sections.append((m.group("title"), []))
        else:
            assert sections, "a panel control before the first section"
            sections[-1][1].append((pids[m.group("pid")], m.group("cap")))
    # Guard against the regex silently skipping a control it cannot read.
    parsed = sum(len(controls) for _, controls in sections)
    assert parsed == body.count("pid::"), f"parsed {parsed} panel controls, the table names {body.count('pid::')}"
    return sections


def cells(line):
    return [c.strip() for c in line.strip().strip("|").split("|")]


def parse_manual(text):
    """Control rows and description bullets inside the controls markers.
    rows: [(section, caption, id, range, default, auto, line)];
    bullets: [(section, caption, id, line)]; headings: [section, ...]."""
    assert text.count(BEGIN) == 1 and text.count(END) == 1, "controls markers missing or repeated"
    block = text.split(BEGIN, 1)[1].split(END, 1)[0]
    section, rows, bullets, headings = None, [], [], []
    for n, line in enumerate(block.splitlines(), 1):
        if line.startswith("### "):
            section = line[4:].strip()
            headings.append(section)
        elif line.startswith("|"):
            c = cells(line)
            if len(c) >= 2 and re.fullmatch(r"`[^`]+`", c[1]):
                assert len(c) == 6, f"control row with {len(c)} cells: {line}"
                rows.append((section, c[0], c[1].strip("`"), c[2], c[3], c[4], n))
        else:
            m = re.match(r"- \*\*(.+?)\*\* \(`([^`]+)`\)", line)
            if m:
                bullets.append((section, m.group(1), m.group(2), n))
    return rows, bullets, headings


def number(v):
    return str(int(v)) if float(v).is_integer() else f"{v:g}"


def problems(manual_text, params, panel):
    """Every way the manual disagrees with the schema and panel, as messages."""
    out = []
    rows, bullets, headings = parse_manual(manual_text)
    where = {}
    for title, controls in panel:
        for pid, caption in controls:
            where[pid] = (title, caption)
    for pid, spec in params.items():
        where.setdefault(pid, (UNLISTED_SECTION, spec["name"]))

    expected_order = [t for t, _ in panel] + ([UNLISTED_SECTION] if any(p not in {c for _, cs in panel for c, _ in cs} for p in params) else [])
    if headings != expected_order:
        out.append(f"section headings {headings} != panel sections {expected_order}")

    seen = {}
    for section, caption, pid, rng, default, auto, line in rows:
        if pid not in params:
            out.append(f"line {line}: unknown parameter id {pid}")
            continue
        if pid in seen:
            out.append(f"line {line}: {pid} documented twice (also line {seen[pid]})")
        seen[pid] = line
        spec = params[pid]
        want_section, want_caption = where[pid]
        if section != want_section:
            out.append(f"{pid}: under '{section}', the panel has it in '{want_section}'")
        if caption != want_caption:
            out.append(f"{pid}: caption '{caption}', the panel shows '{want_caption}'")
        if auto != ("Yes" if spec["automatable"] else "No"):
            out.append(f"{pid}: automatable column '{auto}', schema says {spec['automatable']}")
        if not default:
            out.append(f"{pid}: no default")
        if spec["kind"] == "choice":
            if not rng.startswith(CHOICES):
                out.append(f"{pid}: choice parameter without a '{CHOICES}' list")
            else:
                listed = rng[len(CHOICES):].split(" / ")
                if listed != spec["choices"]:
                    out.append(f"{pid}: choices {listed} != schema {spec['choices']}")
        else:
            if CHOICES in rng:
                out.append(f"{pid}: not a choice parameter but lists choices")
            want = "Off / On" if spec["kind"] == "toggle" else f"{number(spec['min'])}{DASH}{number(spec['max'])}"
            # Anchored: "0-600" must not pass for "0-60".
            if not re.match(re.escape(want) + r"(?![\d.])", rng):
                out.append(f"{pid}: range '{rng}' does not start with '{want}'")
    for pid in params:
        if pid not in seen:
            out.append(f"{pid} ({params[pid]['name']}) is not documented")

    described = {}
    for section, caption, pid, line in bullets:
        if pid not in params:
            out.append(f"line {line}: description of unknown parameter id {pid}")
            continue
        if pid in described:
            out.append(f"line {line}: {pid} described twice")
        described[pid] = line
        if (section, caption) != where[pid]:
            out.append(f"line {line}: description of {pid} as '{caption}' in '{section}', panel: {where[pid]}")
    for pid in params:
        if pid in seen and pid not in described:
            out.append(f"{pid} has a table row but no description")
    return out


@pytest.fixture(scope="module")
def schema():
    return parse_schema(SCHEMA.read_text(encoding="utf-8"), FX_CHAIN.read_text(encoding="utf-8"))


@pytest.fixture(scope="module")
def panel():
    return parse_panel(PANEL.read_text(encoding="utf-8"), SCHEMA.read_text(encoding="utf-8"))


def test_schema_parser_reads_every_parameter(schema):
    # 94 entries when this test was written (IDs are only ever appended); a
    # regex that stopped early would show here.
    assert len(schema) >= 94
    assert schema["lpf_key_track"]["choices"] == ["Off", "Half", "Full"]
    assert len(schema["fx_a_type"]["choices"]) == 10 and len(schema["fx_b_type"]["choices"]) == 14
    assert schema["chord_learn"]["automatable"] is False


def test_manual_documents_every_control(schema, panel):
    found = problems(MANUAL.read_text(encoding="utf-8"), schema, panel)
    assert not found, "USER_MANUAL.md is out of step with the schema:\n" + "\n".join(found)


# The checks themselves can fail: small synthetic manuals with one fault each.
TOY_PARAMS = {
    "a_knob": {"name": "A Knob", "min": 0.0, "max": 127.0, "kind": "continuous", "choices": None, "automatable": True},
    "a_mode": {"name": "A Mode", "min": 0.0, "max": 1.0, "kind": "choice", "choices": ["Up", "Down"], "automatable": True},
    "a_hidden": {"name": "A Hidden", "min": 0.0, "max": 1.0, "kind": "toggle", "choices": None, "automatable": False},
}
TOY_PANEL = [("Sec", [("a_knob", "Knob"), ("a_mode", "Mode"), ("a_hidden", "Hidden")])]
TOY_ROWS = {
    "a_knob": "| Knob | `a_knob` | 0–127 | 64 | Yes | — |",
    "a_mode": "| Mode | `a_mode` | Choices: Up / Down | Up | Yes | — |",
    "a_hidden": "| Hidden | `a_hidden` | Off / On | Off | No | — |",
}
TOY_BULLETS = {
    "a_knob": "- **Knob** (`a_knob`) turns.",
    "a_mode": "- **Mode** (`a_mode`) picks.",
    "a_hidden": "- **Hidden** (`a_hidden`) hides.",
}


def toy(rows=None, bullets=None, heading="Sec"):
    rows = TOY_ROWS if rows is None else rows
    bullets = TOY_BULLETS if bullets is None else bullets
    return "\n".join([BEGIN, f"### {heading}", *rows.values(), *bullets.values(), END])


def test_toy_manual_passes():
    assert problems(toy(), TOY_PARAMS, TOY_PANEL) == []


@pytest.mark.parametrize(
    "fault, rows, bullets, heading, expect",
    [
        ("missing row", {k: v for k, v in TOY_ROWS.items() if k != "a_knob"}, None, "Sec", "a_knob (A Knob) is not documented"),
        ("unknown id", {**TOY_ROWS, "a_knob": TOY_ROWS["a_knob"].replace("a_knob", "a_knub")}, None, "Sec", "unknown parameter id a_knub"),
        ("wrong choices", {**TOY_ROWS, "a_mode": TOY_ROWS["a_mode"].replace("Up / Down", "Down / Up")}, None, "Sec", "choices"),
        ("wrong flag", {**TOY_ROWS, "a_hidden": TOY_ROWS["a_hidden"].replace("| No |", "| Yes |")}, None, "Sec", "automatable"),
        ("wrong range", {**TOY_ROWS, "a_knob": TOY_ROWS["a_knob"].replace("0–127", "0–255")}, None, "Sec", "range"),
        ("longer maximum", {**TOY_ROWS, "a_knob": TOY_ROWS["a_knob"].replace("0–127", "0–1270")}, None, "Sec", "range"),
        ("decimal maximum", {**TOY_ROWS, "a_knob": TOY_ROWS["a_knob"].replace("0–127", "0–127.5")}, None, "Sec", "range"),
        ("wrong section", None, None, "Other", "panel has it in 'Sec'"),
        ("no description", None, {k: v for k, v in TOY_BULLETS.items() if k != "a_mode"}, "Sec", "no description"),
        ("duplicate", {**TOY_ROWS, "dup": TOY_ROWS["a_knob"]}, None, "Sec", "documented twice"),
    ],
)
def test_checker_catches(fault, rows, bullets, heading, expect):
    found = problems(toy(rows, bullets, heading), TOY_PARAMS, TOY_PANEL)
    assert any(expect in p for p in found), f"{fault}: not caught, got {found}"


def test_schema_parser_resolves_named_ranges():
    schema_text = (
        'inline constexpr const char* fxType = "fx_type";\n'
        'inline constexpr const char* kNames[] = { "Off", "One", "Two", "Three" };\n'
        "inline constexpr ParamSpec kParams[] = {\n"
        "    { pid::fxType, \"FX\", 0, dsp::fx::kSlotATypeCount - 1, Kind::choice, detail::kNames, NOCTURNE_FIELD (fx.type) },\n"
        "};\n"
    )
    fx_text = "enum class Type\n{\n    off = 0,\n    one, two, // comment\n    three,\n    count\n};\n" \
              "inline constexpr int kSlotATypeCount = static_cast<int> (Type::three); // Off + 2\n"
    parsed = parse_schema(schema_text, fx_text)
    assert parsed["fx_type"]["choices"] == ["Off", "One", "Two"]


def test_panel_parser_refuses_an_unreadable_control():
    schema_text = 'inline constexpr const char* a = "a_param";\ninline constexpr const char* b = "b_param";\n'
    good = 'kPanelSections = {\n    { "Sec", { { pid::a, "A" }, { pid::b, "B", Widget::ledColumn } } },\n};\n'
    assert parse_panel(good, schema_text) == [("Sec", [("a_param", "A"), ("b_param", "B")])]
    bad = 'kPanelSections = {\n    { "Sec", { { pid::a, "A" }, { pid::b, "B", 3 } } },\n};\n'
    with pytest.raises(AssertionError, match="panel controls"):
        parse_panel(bad, schema_text)


def test_schema_parser_refuses_an_unreadable_entry():
    schema_text = (
        'inline constexpr const char* a = "a_param";\n'
        "inline constexpr ParamSpec kParams[] = {\n"
        "    { pid::a, \"A\", 0, 1, Kind::toggle, nullptr, NOCTURNE_FIELD (a) },\n"
        "    { pid::a, \"A\", 0, 1, Kind::toggle, nullptr, SOMETHING_ELSE (a) },\n"
        "};\n"
    )
    fx_text = "enum class Type\n{\n    off = 0,\n    count\n};\n"
    with pytest.raises(AssertionError, match="not parsed"):
        parse_schema(schema_text, fx_text)
