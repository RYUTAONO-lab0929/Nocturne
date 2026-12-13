# Signal Flow

Evidence tags per `docs/research/REFERENCES.md`. `[D]` = DOCUMENTED, `[I]` = INFERRED, `[U]` = UNVERIFIED.

## 1. Per-voice audio path (×6 voices [D] OM p.1)

```
                    Slop/Vintage drift [D OM p.20, ADD p.5]
                               |
 note pitch, glide [D p.49], PB [D p.57], transpose/master tune [D p.13]
                               |
          +--------------------+-------------------+
          v                                        v
   +-------------+   hard sync (Osc2 -> Osc1)  +-------------+
   |   OSC 1     |<----------------------------|   OSC 2     |  Low Freq / Key off [D p.19]
   | tri~saw~pw  |       [D p.19]              | tri~saw~pw  |
   +------+------+                             +------+------+
          |  \__ /2 -> triangle SUB OCT [D p.21; derivation I]  |
          |                                           |----> Poly Mod source "Osc 2" [D p.36]
          v                                           v
   +-------------------------------------------------------------+
   | MIXER: Osc1 lvl, Osc2 lvl, Sub lvl, Noise lvl  [D p.21]      |  WHITE NOISE [D p.21]
   +------------------------------+------------------------------+
                                  | (can overdrive next stage [D p.21]; saturation shape [U])
                                  v
              +---------------------------------------------+
              |  FILTER BLOCK  [D p.22]                      |
              |  HPF 2-pole 12dB/oct resonant                |
              |  LPF 4-pole 24dB/oct resonant, self-osc      |
              |  ORDER: HYPOTHESIS H1 = HPF -> LPF  [U]      |
              +----------------------+----------------------+
                                     |  "after passing through the filters" [D p.26]
                                     v
              +---------------------------------------------+
              |  VCA  (Amp Env x Env Amt, vel, LFO, AT) [D p.26-28, p.35, p.61]
              +----------------------+----------------------+
                                     v
              +---------------------------------------------+
              |  PAN (Pan Spread, alternating L/R per voice) [D p.59]
              |  Global Mono setting defeats pan [D p.17]     |
              +----------------------+----------------------+
                                     v  stereo
                              to voice summing bus
```

### Filter order hypotheses

- **H1 (default for Nocturne): HPF → LPF in series.** [I] Basis: the manual describes combined use as a band-pass [D p.22], which any series order yields; HPF-first is common in designs where the LPF is the primary voiced filter and keeps the self-oscillating LPF last so its sine output is not attenuated by the HPF. Not documented.
- **H2: LPF → HPF in series.** [I] Equally consistent with the band-pass statement. With H2, LPF self-oscillation below HPF cutoff would be removed.
- **H3: parallel.** [I] Unlikely; parallel HP+LP does not yield a band-pass but a notch-like response, contradicting [D p.22].
- Resolution requires hardware test U-FLT-5. Nocturne keeps the order switchable internally until verified: `Voice::setFilterOrder`, default H1; H2 is the other setting, and H3 is not implemented. See docs/architecture/FILTER_ORDER.md (NOC-DSP-HPF-002).

## 2. Per-voice modulation (control rate / audio rate)

```
 Filter Env (ADSR) [D p.24] --+--> LPF cutoff (LP env amt, bipolar, ×vel if LP vel on) [D p.23]
                              +--> HPF cutoff (HP env amt, bipolar, ×vel if HP vel on) [D p.23]
                              +--> Poly Mod "Filter Env" amt (bipolar) [D p.36-37]
 Osc 2 output ----------------+--> Poly Mod "Osc 2" amt (bipolar) [D p.36-37]
 Poly Mod sum ----> {Freq 1, Shape 1, PW 1, LPF, HPF} on/off each [D p.36-37]
 Amp Env (ADSR) ---> VCA (Amp env amt, ×vel if on) [D p.26-28]
 Key tracking ----> LPF/HPF (off/half/full) [D p.23]
```

## 3. Global modulation

```
 LFO (tri/saw/revsaw/square/random/+noise) [D p.34-35]  (global? [I])
   depth = Initial Amt + Mod Wheel (+/- Aftertouch if "LFO Amt" dest) [D p.35, p.58, p.61; summing law U]
   --> {Freq 1, Freq 2, PW 1+2, Amp, LPF, HPF} on/off each [D p.35]
 Aftertouch (channel) amt bipolar --> {Freq 1, Freq 2, LFO Amt, Amp, LPF, HPF} [D p.60-61]
 Pitch wheel --> osc pitch (0-12 st) [D p.57-59]
 Exp. pedal 1 --> volume ; Exp. pedal 2 / CC74 --> LPF cutoff [D p.11, p.74]
 Clock (BPM 30-250, tap, MIDI clock) --> LFO sync, delay sync, arp, seq [D p.40, p.46]
 MPE (OS1.6.7): per-voice PB ch 2-7, CC74 -> LPF/PW1/PW2/PWA [D ADD p.2-4]
```

## 4. Global (post-voice) audio path

```
 6 voices (stereo, panned) --> SUM (stereo)
        |
        v
 +--------------------------------------------------+
 | Program Volume (prgm vol) [D p.47]; MIDI CC7     |  position vs distortion [U]
 +--------------------------------------------------+
        v
 +--------------------------------------------------+
 | STEREO ANALOG DISTORTION, amount [D p.48]         |  Nocturne: fx::Distortion
 +--------------------------------------------------+
        |  order DISTORTION -> FX : hypothesis [U]  (test U-OUT-3)
        v
 +------------- FX On/Off (true bypass) [D p.28,31] ----------------+
 |  dry --------------------------------------------------+         |
 |   |                                                    |         |
 |   v   digital 24-bit/48k [D p.28]                       |         |
 |  [FX A: bbd/ddl/CHO/PH1/PH2/PH3/rin/FL1/FL2] --mix A--> |         |
 |                     series [D p.29]                     |         |
 |  [FX B: A-types + HAL/rOO/PLA/SPr] ----------mix B----> |         |
 |  (mix: 0 dry .. 127 wet per slot [D p.31]; law [U])     |         |
 +---------------------------------------------------------+---------+
        v
 Master Volume (global, not programmable) [D p.15] --> L/R out, headphones [D p.12]
   (Nocturne: dsp::MasterVolume after the effects, then dsp::OutputStage; #150)
 Global Stereo/Mono [D p.17]   (Nocturne: stereo_mono; Mono centres the voices, effects stay stereo [U-OUT-4])
```

Notes:
- Effects described as a separate digital chain converted back to analog and blended with Mix [D p.28]; Nocturne implements as dry/wet per slot [I].
- When FX are off the path is fully analog (true bypass) [D p.28] → Nocturne: bit-exact dry pass-through, zero added latency [I].
