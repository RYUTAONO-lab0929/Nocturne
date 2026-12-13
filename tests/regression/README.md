# Audio regression tests (NOC-QA-002, #62)

`test_audio_regression.cpp` renders the JUCE-free engine (`SynthEngine`) and checks
**features** of the audio (pitch, harmonic levels, filter response, envelope
slopes, level, stereo placement, silence, DC, seeded randomness) against
expectations whose **structure** is independent of the code under test: 12-TET
arithmetic, Fourier series of ideal waveforms, closed-form 4-pole cascade and
2-pole SVF responses, the exponential envelope law, analytic gain staging and
the symmetry of the pan law. Nothing is compared with a stored render of the
same code, so a change that moves the sound is caught even if someone
regenerates "goldens".

**Limit.** The design constants inside those formulas are taken from their
cited INFERRED sources, not derived: LPF k = 4.2 x res and pass-band gain
G = 1 + 0.5k/4.2, HPF damping d = 2 - 1.9 x res, attack target 1.3, bus
-11 dB, mixer x 0.5, key-track pivot C4, LPF core at 2x the host rate. A
constant that **changes** is caught; a constant that was **wrong from the
start** is pinned, not verified. Only hardware data (M10) can verify them.

**Evidence.** Every check here is about **Nocturne's own design**: the models
behind the expectations are INFERRED (references per test), and the measured
values are renders of the Nocturne model, UNVERIFIED with respect to any
hardware. None of it is Prophet-6 data: no MEASURED data exists, and passing
these tests says nothing about acoustic identity with the instrument.

## Run

```bash
cmake --preset dsp-only && cmake --build --preset dsp-only
ctest --preset dsp-only -R regression          # 16 tests, ~2 s (Release, M2)
./build/dsp-only/nocturne_regression_tests -s  # every measured value printed
```

The executable `nocturne_regression_tests` is built by every preset and registered with
ctest under the prefix `regression:`, so CI (`scripts/test.sh --asan`: dsp-only and
asan) runs it. Under ASan/UBSan it is compiled with `-O1` (about 4-5 s instead of 32 s).

## Determinism

The engine seeds every random source from fixed constants (voice `prepare`:
noise, Slop OU drift, Vintage spread, start phases; LFO random). The tests use
no other randomness (Catch2's own seed only orders test cases). Verified:

- in the suite: a patch with every random source on (Slop 0.8 + Vintage, random
  LFO to pitch and cutoff, noise, 3-note chord, Pan Spread) renders bit-identically
  in two fresh engines and at block sizes 32, 100, 256 and 2048;
- across processes: two runs of `nocturne_regression_tests -s --order decl`
  print identical output (175 040 lines, every measured value), 2026-12-13;
- two engines on the heap, alive at once (a 4 KB allocation between them) and
  rendered interleaved block by block, give bit-identical L/R, so a seed taken
  from the object's address or from state shared between instances fails.

Bit-exact checks compare renders made by one binary, so they do not depend on
the compiler's floating-point choices. If they fail on another toolchain (e.g.
GCC on x86, which may contract to FMA differently between inlined copies),
build with `-ffp-contract=off` before suspecting the DSP.

## Feature extractors

`AudioFeatures.h` holds small C++ versions of the Python toolkit's definitions
(`tools/analysis`, [docs/qa/ANALYSIS_TOOLKIT.md](../../docs/qa/ANALYSIS_TOOLKIT.md)):
Blackman-Harris single-frequency DFT (amplitude-calibrated, sidelobes -92 dB),
peak frequency by golden-section search on |X(f)|, harmonic amplitudes, RMS
envelope, log-linear decay fit, correlation. The test "feature extractors read
known signals" checks them on analytic signals first:

| Extractor | Known signal | Verified error |
|---|---|---|
| f0 (peak search) | additive sawtooth, 40 partials, 261.63 Hz, 1 s | < 0.005 cent |
| harmonic amplitude | same, harmonics 1-8 | < 0.01 dB |
| decay slope | -80 dB/s exponential, 2 ms RMS frames | < 0.2 % |
| correlation | identical / inverted | > 0.999999 / < -0.999999 |

## Tests, expectations and tolerances

"Observed" is the worst case of the current code (dsp-only Release, Apple M2,
2026-12-13; the ASan/UBSan build prints the same values, one differing in the 17th digit). Each tolerance sits
well above the observed error and the extractor error, and well below the
smallest deliberate change it must catch (the mutants below).

| Test | Expectation (source) | Tolerance | Observed | Why this tolerance |
|---|---|---|---|---|
| pitch, 12-TET | f = 440 x 2^((n-69)/12), notes 28-96, Slop off | 0.1 cent | 0.0003 cent | Nothing analog in the pitch path with Slop off, so the error is numeric only. 10x tighter than the MASTER_PLAN target (±1 cent), so a 1-cent error fails with margin. |
| pitch offsets | coarse +7 / fine +10 c, Osc 2 -12 st -25 c, bend +2, sub = Osc 1 / 2 (intervals add in cents) | 0.1 cent | 0.0003 cent | as above |
| level, absolute | saw partials 2/(πk) up to Nyquist through the open LPF and 20 Hz HPF (textbook responses), x level 0.8 x mixer 0.5 x bus -11 dB ([HEADROOM.md](../../docs/architecture/HEADROOM.md)) | 0.1 dB | 0.009 dB | the only nonlinearity in the path (OTA tanh at peak 0.4) costs < 0.01 dB; 0.1 dB is below any audible staging change and catches a 0.5 dB bus change and a 0.6 dB mixer change |
| level, laws | Master Volume, Osc level and Amp Env Amount halved: -6.02 dB each (linear below the mixer knee) | 0.05 dB | < 0.01 dB | linear stages; a curved law (e.g. square-law) moves these by > 1 dB |
| waveforms | Fourier series relative to the fundamental: saw 1/k; triangle odd 1/k², even < -50 dBc; square odd 1/k, even < -40 dBc; 25 % pulse \|sin(πk/4)\|/k, harmonics 4, 8 < -40 dBc (A3, harmonics 2-9; HPF and open LPF tilt removed by their textbook responses) | 0.1 dB | 0.04 dB | band-limiting (BLEP, half-band) leaves < 0.05 dB below 2 kHz; a pulse-width error of 0.02 fails both pulse checks (mutant below) |
| LPF response | four equal TPT poles with feedback k = 4.2 x res and pass-band gain 1 + 0.5k/4.2: H = G / ((1 + jΩ)^4 + k), Ω pre-warped at the 2x core rate ([LPF_MODELS.md](../../docs/architecture/LPF_MODELS.md), INFERRED); res 0 and 0.5, cutoff 1 kHz, harmonics of 55 Hz down to -45 dB | 0.2 dB | 0.06 dB (at -45 dB) | small signal (Osc level 0.1) keeps the OTA stages linear; residue grows only in the deep skirt. A 5 % cutoff error moves the response by 0.4-0.9 dB near cutoff |
| LPF -12 dB point | four equal poles, no feedback: -12.04 dB at fc | 1 % | 0.12 % | interpolation between harmonics (55 Hz apart) |
| LPF key tracking | key amount 1: cutoff x 2^((n-60)/12) (pivot C4); response at C3, C4, C5 vs the cascade at 250 / 500 / 1000 Hz | 0.2 dB | 0.07 dB | as LPF response |
| brightness vs cutoff | saw centroid gains f0 ln2 / (π²/6) = 0.421 f0 per octave of cutoff for a brick wall; a 24 dB/oct slope approaches it from below | each octave step 0.6-1.15 x 0.421 f0 | 0.66-1.03 | a monotonic, roughly-ideal brightness law; a filter that stops tracking the knob (or tracks at half rate) falls below 0.6 |
| HPF response | 2-pole state-variable high-pass s² / (s² + d s + 1), d = 2 - 1.9 res, at 2x rate (before the LPF, hypothesis H1); res 0 and 0.6, cutoff 400 Hz | 0.1 dB | 0.0002 dB | linear filter, nothing else differs between the two renders |
| attack | aim 1.3, full level at T: 99 % of full at T ln(1.3/0.31)/ln(1.3/0.3) = 0.978 T; 50 % at 0.331 T (AdsrEnvelope.h, INFERRED law) | 2 % (99 %), 3 % (50 %) | 0.4 %, 1.4 % | envelope frames every 1.1 ms (one A5 period) on a 196 ms / 66 ms time; a 1.2 overshoot target fails (mutant below) |
| decay, release | exponential, 1 % (-40 dB) of the span in the set time: slope -40/T dB/s, fit -5 to -35 dB | 2 % | 0.03 % | fit over 30 dB of a clean exponential; halving a time doubles the slope |
| sample-rate independence | the same pitch (0.1 cent) and release slope (2 %) at 44.1, 48 and 96 kHz | as above | 0.14 % | per-sample coefficients must be derived from the rate |
| LFO rate | tremolo (triangle to Amp) at 2 and 7.5 Hz: envelope spectrum peak = Rate | 0.5 % | 0.006 % | 2 s of envelope; a 1 % rate error fails |
| stereo | Spread 0: L == R bit-exact; Spread 1: first note alone on the left, second on the right (> 60 dB separation); L + R of the spread render == the centred render (< -100 dB error, mono compatibility); \|correlation\| < 0.2 for two notes; global Mono: L == R | as stated | separation 124 dB, sum error at float rounding | the pan law keeps the near channel at unity and scales the far one by 1 - w (INFERRED, U-OUT-1): at w = 1 the sum is exact. Which side the first note takes is a fixed convention (left), pinned so a channel swap shows. |
| silence, DC | exact 0 before the first note and after the release + filter latency; All Sound Off silences at once; 10 % pulse + noise: \|mean\| < -40 dB re RMS (the HPF has zero DC gain); no NaN/Inf | as stated | DC -77 dB | DC through a 2-pole HPF decays within 50 ms; -40 dB leaves room for the noise source's random mean over 0.5 s |
| determinism | see above | bit-exact | bit-exact | seeded sources; anything else is a bug |
| Slop law | detune = OU(unit) x 25 cents x slop² (SlopDrift.h, INFERRED), same seeded path at every amount: pitch track (0.2 s frames, 2.8 s) at slop 0.5 is 4.00x the one at 0.25 (least-squares gain); slop 0: every frame < 0.05 cent; slop 0.5 RMS in 0.6-19 cents | ratio 2 % | ratio 0.003 %; RMS 4.7 cents | the ratio removes the random path; frame averaging of a slow drift is linear to < 0.01 %. The RMS band (0.1x-3x the stationary 6.25 cents) only rejects gross scale errors: one 2.8 s path of a 1 s-correlated process is a single small sample |

## Mutation check

Each mutant is a plausible one-line DSP regression, applied to `src/dsp`, the
suite rebuilt and run, then the file restored (2026-12-13). Every mutant fails
at least one test; the clean tree passes.

| Mutant | Fails |
|---|---|
| Osc 1 fine tune +1 cent | pitch offsets, 12-TET, sample-rate independence, Slop law |
| A4 reference 440 -> 440.5 Hz (2 cents) | pitch offsets, 12-TET, sample-rate independence, Slop law |
| LPF cutoff x 1.05 | LPF response, brightness / key tracking |
| LPF resonance k max 4.2 -> 4.0 | LPF response |
| HPF damping 2 - 1.9r -> 2 - 1.7r | HPF response |
| all envelope times halved | attack, decay, release, sample-rate independence |
| release time halved (note-off only) | release, sample-rate independence |
| attack overshoot target 1.3 -> 1.2 | attack |
| stereo channels swapped | stereo |
| pan far-channel law 1 - w -> 1 - 0.9w | stereo |
| voice bus gain 0.2818 -> 0.2985 (+0.5 dB) | level |
| mixer gain 0.5 -> 0.47 (-0.5 dB) | level |
| Slop curve slop² -> slop | Slop law |
| LFO rate +1 % | LFO rate |
| pulse width +0.02 | waveforms (square, 25 % pulse) |
| noise seed shared across engines (static counter) | determinism (both tests) |
| noise seed + object address (`seed + (uint32_t) this`) | determinism, two engines alive at once (the sequential test reuses one address and misses it) |

## Changing a tolerance

Tolerances may only be loosened with a reason recorded here (a new extractor
limit, a documented model change), never to make a regression pass
(MASTER_PLAN §1.4). A deliberate model change that moves a feature should
change the **expectation** (with its source), not the tolerance.
