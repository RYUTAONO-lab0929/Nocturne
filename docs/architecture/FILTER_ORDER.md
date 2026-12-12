# Filter order (NOC-DSP-HPF-002)

Status: refs #23. The hardware's series order of the HPF and the LPF is UNVERIFIED (U-FLT-5). Nocturne implements both series orders, switchable internally, and defaults to hypothesis **H1, HPF → LPF** (`docs/specs/SIGNAL_FLOW.md`). Nothing here is a hardware measurement.

## The switch

`Voice::setFilterOrder (Voice::FilterOrder::hpfThenLpf | lpfThenHpf)`. The default is `Voice::kDefaultFilterOrder = hpfThenLpf`.
- It is not a panel control and not a saved parameter. It exists so the two orders can be compared against hardware once U-FLT-5 is measured.
- Like the quality setting, it reaches a voice only while that voice is idle. A request made during a note waits until the voice goes idle or the next note starts from idle. Applying it resets the HPF and re-primes the control delays, which would silence a sounding note for 47 samples. Requesting the order already in use does nothing.

## Signal path per order

| | H1: HPF → LPF (default) | H2: LPF → HPF |
|---|---|---|
| Chain | mixer summing stage → HPF → LPF core → half-band down | mixer summing stage → LPF core → half-band down → HPF |
| HPF rate | the LPF core's rate (2x below 176.4 kHz, else 1x) | the base rate |
| HPF control delay | 23 + ½ samples, as the LPF's (the core sees its input that late) | 47 samples, as the VCA's (the LPF's output latency) |

- **Same timing in both orders.** A cutoff change computed for sample *t* reaches the output at *t* + 47 (or at once at 1x).
- **Same HPF ceiling in both orders.** In H1 the HPF cutoff is still clamped at 0.45 × the base rate, so moving it into the 2x domain does not extend its range. Coefficients are computed once per base sample.
- **The summing stage comes first in both orders.** The mixer's nonlinearity (`MIXER_MODEL.md`) always sits before both filters.

## What changes with the order

- **The linear case does not change.** With no resonance and the mixer below its knee, the two filters commute: both orders give the same band-pass (within 1 % RMS at 44.1, 48, 96 and 192 kHz).
- **A nonlinear LPF does change.** When the ladder is driven or highly resonant, the two orders differ, because the HPF changes what reaches the LPF's nonlinearity. These differences were simulated in the PR #144 review (RMS difference / RMS):
  - hot mix, LPF 600 Hz res 0.9, HPF 2 kHz: −15 dB;
  - hot mix, LPF 1 kHz res 0.8, HPF 400 Hz: −26 dB;
  - one oscillator, only the HPF resonant: −45 dB.
- **Self-oscillation is the extreme case.** In H1 a self-oscillating LPF rings through, because the HPF only shapes its input. In H2 the HPF removes the ring: at 300 Hz under a 3 kHz HPF it drops by ≥ 26 dB (tested), and the simulation gives 42.5–42.8 dB at 44.1–192 kHz. This is the audible test that tells the hypotheses apart (U-FLT-5).

Before this change the code ran H2 while the specs named H1 the default. The default sound changes in the nonlinear cases above; in the linear range it changes only by the HPF's small rate difference. With H2 selected, the voice is bit-identical to the code before this change (checked in review at 4 rates × 3 quality modes, with Vintage, Poly Mod and LFO to both filters).

## Tests

`tests/unit/test_filter_order.cpp` covers:
- the default is H1;
- both orders commute in the linear range, at 4 rates and in all 3 quality modes (RMS within 1 %; per-sample difference up to 3.6 % of the RMS, test limit 6 %);
- H1 keeps the LPF's self-oscillation while H2 removes it;
- switching after `prepare()` equals choosing before, and switching back leaves no trace;
- both orders stay finite and bounded at the extremes (5 rates × 3 modes);
- a change made during a note waits for the voice to be idle: no gap, no change, and the next note matches a voice switched while idle.

`tests/unit/test_newton_lowpass.cpp` ("cutoff modulation act on the audio they were computed for") now checks the HPF step in both orders. Against a twin whose HPF never opens, the output's first difference above 1e-3 is pinned to the sample: 48 in H1 and 47 in H2. H1's first effect passes through the LPF core first; at a 1e-5 threshold both are 47. One sample of misalignment would change a fast HPF sweep by about −24 dB.

Mutants:
- **Caught:**
  - the H1 HPF delayed 47, 22, 24 or 25 instead of 23;
  - the H1 HPF at the base rate;
  - the default flipped;
  - the HPF before the summing stage;
  - `setFilterOrder` not reconfiguring, or applying during a note.
- **Near-equivalent, documented:**
  - no half-sample average (23 vs 23.5; the LPF's controls are not pinned there either). This is ≈ −30 dB on a 200 Hz HPF sweep at 48 kHz, −37 dB at 96 kHz, and −14 dB on an extreme 19 kHz sweep;
  - no priming of the previous HPF control: no difference in the review's scenarios, because the upsampler is reset at a note start and the HPF's input there is 0;
  - an H1 clamp at the core rate: it acts only on cutoffs above 0.45 × the base rate (−24 to −31 dB in those extreme cases, 0 otherwise);
  - no re-prime on a switch: no difference, because switching is idle-only and `start()` re-primes.
