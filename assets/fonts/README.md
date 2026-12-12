# Bundled fonts

Both fonts are licensed under the **SIL Open Font License 1.1** (`OFL.txt` next to each font). The OFL allows bundling and embedding a font in software, including AGPL software, as long as the font is not sold by itself and the licence travels with it. The files are unmodified, so the Reserved Font Names do not restrict us.

| Family | File | Use | Designer | Licence | SHA-256 |
|---|---|---|---|---|---|
| Tenor Sans | `TenorSans/TenorSans-Regular.ttf` | panel lettering, captions, values, menus | Denis Masharov | OFL-1.1 (`TenorSans/OFL.txt`) | `350c882fa9f19927ed108371691d393d5dc1c209edde8472cab8aa8013241366` |
| Pinyon Script | `PinyonScript/PinyonScript-Regular.ttf` | the "Nocturne" logotype only | Nicole Fally (SorkinType) | OFL-1.1 (`PinyonScript/OFL.txt`) | `4aab130a6ed27f8b8117738c84a5602edf9300cdcc0651a9a65bf96f451ac29a` |

Source: the `google/fonts` repository at commit `97b86ff6f36da243cc5de16185f9e82eebec2970`, folders `ofl/tenorsans` and `ofl/pinyonscript`. `METADATA.pb` and `FONTLOG.txt` are copied from the same folders, unchanged.

The fonts are compiled into the plug-in as binary data (`NocturneFonts` target in `CMakeLists.txt`). Any new font must be OFL or another AGPLv3-compatible licence, with its licence file next to it and a row here and in `THIRD_PARTY_NOTICES.md`.
