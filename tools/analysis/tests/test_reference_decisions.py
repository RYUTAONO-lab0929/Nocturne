# SPDX-License-Identifier: AGPL-3.0-only
"""Every documented inconsistency in docs/research/REFERENCES.md carries a decision
(NOC-RES-003, #8). Not an audio test: it lives here because this is the Python
suite CI already runs. Fails if an item loses a field, a field is left empty,
the decision has no evidence tag, or the numbering has gaps."""
import re
from pathlib import Path

import pytest

REFERENCES = Path(__file__).resolve().parents[3] / "docs" / "research" / "REFERENCES.md"
SECTION = "## Known inconsistencies inside the official documents"
FIELDS = ("Reading A", "Reading B", "Decision", "Rationale", "Evidence", "Code", "Follow-up")
TAGS = ("DOCUMENTED", "INFERRED", "UNVERIFIED", "UNSUPPORTED")


def parse_items(text):
    """{number: (title, {field: value})} for the '### N. title' items of SECTION."""
    assert SECTION in text, "inconsistency section missing from REFERENCES.md"
    body = text.split(SECTION, 1)[1]
    body = re.split(r"^## ", body, maxsplit=1, flags=re.M)[0]  # stop at the next top-level section
    items = {}
    for m in re.finditer(r"^### (\d+)\. (.+?)\n(.*?)(?=^### |\Z)", body, flags=re.M | re.S):
        fields = dict(re.findall(r"^- \*\*([^*]+?):\*\*[ \t]*(.*)$", m.group(3), flags=re.M))
        items[int(m.group(1))] = (m.group(2).strip(), fields)
    return items


def test_items_present_and_numbered_without_gaps():
    items = parse_items(REFERENCES.read_text(encoding="utf-8"))
    assert len(items) >= 10  # the ten recorded by NOC-RES-001 plus any added since
    assert sorted(items) == list(range(1, len(items) + 1))


@pytest.mark.parametrize("field", FIELDS)
def test_every_item_has_field(field):
    for number, (title, fields) in parse_items(REFERENCES.read_text(encoding="utf-8")).items():
        assert fields.get(field, "").strip(), f"item {number} ({title}) has no {field}"


def test_evidence_uses_a_known_tag_and_never_measured():
    for number, (title, fields) in parse_items(REFERENCES.read_text(encoding="utf-8")).items():
        evidence = fields.get("Evidence", "")
        assert any(tag in evidence for tag in TAGS), f"item {number} ({title}): no evidence tag"
        assert "MEASURED" not in evidence, f"item {number} ({title}): no MEASURED data exists"


def test_parser_rejects_an_item_without_decision():
    """The check itself can fail: an item missing its Decision is caught."""
    broken = f"{SECTION}\n\n### 1. Example\n\n- **Reading A:** a\n- **Reading B:** b\n"
    _, fields = parse_items(broken)[1]
    assert "Decision" not in fields
