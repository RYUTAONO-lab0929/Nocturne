# Filter order (NOC-DSP-HPF-002)

Status: refs #23. The hardware's series order of the HPF and the LPF is UNVERIFIED (U-FLT-5). Nocturne implements both series orders, switchable internally, and defaults to hypothesis **H1, HPF → LPF** (`docs/specs/SIGNAL_FLOW.md`). Nothing here is a hardware measurement.

## The switch

`Voice::setFilterOrder (Voice::FilterOrder::hpfThenLpf | lpfThenHpf)`. The default is `Voice::kDefaultFilterOrder = hpfThenLpf`.
- It is not a panel control and not a saved parameter. It exists so the two orders can be compared against hardware once U-FLT-5 is measured.
- Call it before `prepare()` or while the voice is idle. It resets the HPF and re-primes the control delays.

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
- **A resonant LPF under a higher HPF does change.** In H1 a self-oscillating LPF rings through, because the HPF only shapes its input. In H2 the HPF removes the ring: at 300 Hz under a 3 kHz HPF it drops by ≥ 26 dB, and the simulation gives ≈ 43 dB. This is the audible test that tells the hypotheses apart (U-FLT-5).

Before this change the code ran H2 while the specs named H1 the default. The default sound therefore changes only in the second case above, plus the small rate difference of the HPF.

## Tests

`tests/unit/test_filter_order.cpp` covers:
- the default is H1;
- both orders commute in the linear range, at 4 rates and in all 3 quality modes;
- H1 keeps the LPF's self-oscillation while H2 removes it;
- switching after `prepare()` equals choosing before, and switching back leaves no trace;
- both orders stay finite and bounded at the extremes (5 rates × 3 modes).

`tests/unit/test_newton_lowpass.cpp` ("cutoff modulation act on the audio they were computed for") now checks the HPF step in both orders. The output must start changing at 47 samples (±3) against a twin whose HPF never opens: 47 in H1 and 48 in H2 were simulated.

Mutants:
- **Caught:** the H1 HPF delayed 47 instead of 23, the H1 HPF at the base rate, the default flipped, the HPF before the summing stage, and `setFilterOrder` not reconfiguring.
- **Near-equivalent, documented:**
  - no half-sample average (23 vs 23.5; the LPF's controls are not pinned there either);
  - no priming of the previous HPF control (one base sample at a note start, while the delayed VCA gain is still 0);
  - an H1 clamp at the core rate (cutoffs above 21.6 kHz only);
  - no re-prime on a switch (switching is idle-only, and `start()` re-primes).
