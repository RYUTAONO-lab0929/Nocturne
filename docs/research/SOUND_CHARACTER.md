# Sound Character

Tags/citations: see `REFERENCES.md`. No listening tests or measurements were performed; everything here is either a documented claim by Sequential or INFERRED.

## 1. Documented descriptors

| Claim | Source |
|---|---|
| Aims for vintage warmth/presence with modern stability | DOCUMENTED [OM p.1] |
| Oscillators very stable; vintage feel added via Slop | DOCUMENTED [OM p.17, p.20] |
| Tuning instability is a large part of vintage "warm and fat" sound | DOCUMENTED (manufacturer opinion) [OM p.20] |
| LPF inspired by the original Prophet-5 | DOCUMENTED [WEB] |
| Continuously variable waveshapes give "in-between" timbres | DOCUMENTED [OM p.17-18] |
| Intentionally no output limiting; levels can be overloaded for effect | DOCUMENTED [OM p.21, p.59] |
| Analog distortion character depends on program's harmonic content | DOCUMENTED [OM p.48] |
| BBD delay warmer than digital due to treble loss | DOCUMENTED [OM p.32] |
| Unison: up to 12 oscillators on one note, very dense | DOCUMENTED [OM p.50] |
| Vintage mode gives looser, more organic sound | DOCUMENTED [ADD p.1] |
| Marketing: "rich, warm, expressive", "punchy", "balanced", sits in a mix without overpowering | DOCUMENTED (marketing) [WEB] |

## 2. Inferred sonic signature (for Nocturne voicing targets)

All INFERRED from the architecture; to be validated only by ear against references the team is legally allowed to use.

1. **Two-filter shaping**: 2-pole HPF lets patches thin the low end without killing resonance character; combination gives band-pass "nasal" tones. HPF resonance adds low-mid emphasis useful for bass "honk".
2. **4-pole LPF**: smooth 24 dB rolloff; resonance near self-oscillation adds a sine-like whistle; INFERRED some bass loss at high resonance.
3. **Poly Mod**: FM and filter-env-to-pitch sweeps (sync leads) are central to the "Prophet" vocabulary.
4. **Gain staging**: mixer levels near maximum drive the filter input into soft saturation — key to "fat" sound. Nocturne should model filter input saturation and never hard-clip internally.
5. **Stereo**: per-voice pan spread + stereo effects; the dry analog path is otherwise per-voice mono summed to stereo.
6. **Distortion**: post-voice stereo analog drive, from subtle warmth to aggressive edge.
7. **Envelopes**: manufacturer preference stated as "snappy" [OM p.25] — fast attacks/decays are a priority for percussive basses and plucks.

## 3. Calibration targets requiring ears (not measurable here)

See `UNKNOWN_PARAMETERS.md`. Voicing must be done with original Nocturne presets; do not copy factory programs.
