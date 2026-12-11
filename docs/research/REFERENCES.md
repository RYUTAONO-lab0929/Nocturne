# References

Access date for all sources: **2026-12-12**.

## Evidence tags used across docs/research and docs/specs

| Tag | Meaning |
|---|---|
| **DOCUMENTED** | Stated in an official Sequential document. Always cited as `[doc p.N]`. |
| **INFERRED** | Engineering reasoning from documented facts or general analog-synth practice. Basis is stated. |
| **UNVERIFIED** | No official source found; placeholder or open question. |
| ~~MEASURED~~ | Not used. No Prophet-6 hardware measurements exist in this project. |

## Citation keys

| Key | Document | Version / date | URL | Status |
|---|---|---|---|---|
| `OM` | Prophet-6 Operation Manual | Manual v2.1 (PDF created 2019-02-15, modified 2021-02-12, 100 PDF pages; title page states "Operation Manual") | https://www.sequential.com/wp-content/uploads/2021/02/Prophet-6-Operation-Manual-2.1.pdf | Accessed, fully read |
| `ADD` | Prophet-6 OS 1.6.7 Addendum | OS 1.6.7, 6 pages | https://sequential.com/wp-content/uploads/2022/02/Prophet-6-Manual-Addendum-OS-v1.6.7.pdf | Accessed, fully read |
| `WEB` | Prophet-6 product page incl. "Prophet-6 Specifications" list | page © 2025 | https://sequential.com/modern-analog/prophet-6/ | Accessed |
| `DOCPAGE` | Prophet-6 documentation download page | page © 2025 | https://sequential.com/support/download/prophet-6-documentation/ | Accessed (index page only) |

Other documents linked from `DOCPAGE` but **not read** for this research:
- German manual (Benutzerhandbuch): https://sequential.com/wp-content/uploads/2022/04/Prophet-6-Handbuch.pdf
- Factory preset list: https://sequential.com/wp-content/uploads/2015/06/Prophet-6-Factory-Presets.pdf
- OS update page referenced in ADD p.1: https://www.sequential.com/updating-the-prophet-6-os/

## Page numbering convention

`OM p.N` uses the **printed page number** at the foot of each manual page (PDF page index = printed page + 10). Front-panel diagram is OM p.1; the MIDI appendix is OM pp.72-84. `ADD p.N` uses the printed page number of the addendum (pp.1-5).

## Known inconsistencies inside the official documents

These are recorded so implementers do not treat any single number as authoritative:

1. Effect type list on OM p.31 ("Type:") omits PH3, rin, FL1, FL2, which appear in the lists on OM pp.29-30 and 33. NRPN 119 (FX 1 Select) is documented as 0-5 and NRPN 127 (FX 2 Select) as 0-9 [OM p.80], fewer values than the type lists contain. **INFERRED**: the NRPN table predates OS additions.
2. Effect parameter table on OM p.32 omits PH3, rin, FL1, FL2. PH3 and rin are described in prose on OM p.33; FL1/FL2 parameters are not described anywhere.
3. Pitch-bend range: UI 0-12 semitones [OM p.59]; WEB says 1 to 12; NRPN 31 range is 0-24 [OM p.79].
4. Resonance: Pot Mode example states an internal range of 0-127 [OM p.15]; NRPN 46/50 give 0-255 [OM p.79].
5. Aftertouch curves: 4 curves (0-3) [OM p.16]; 8 curves (0-7) since OS 1.6.7 [ADD p.5]; NRPN 1042 0-3 [OM p.78].
6. MIDI Clock NRPN 1027: 0-3 in the global table [OM p.78], 0-4 in the program-table continuation [OM p.80]. MIDI Out NRPN 1033: 0-3 [OM p.78] vs 0-1 [OM p.80].
7. LFO first waveshape: "triangle" in OM p.34-35; "sine" in WEB spec list.
8. Unison voice count: 2-6 [OM p.53]; WEB says "from one to all six voices".
9. Clock-synced delay table [OM p.31] lists "4t" as 1 beat and "8t" as 1/2 beat (same as straight 4 and 8). **INFERRED** to be a typo; triplet values are more plausibly 2/3 and 1/3 beat.
10. MIDI appendix is titled "Appendix C" while OM p.14 refers readers to "Appendix D" for CC/NRPN lists.
