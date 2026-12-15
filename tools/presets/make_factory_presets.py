#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Generates Nocturne's factory presets (NOC-PRESET-001, #60).

Every patch here is original Nocturne content, designed for this project. None is
copied from, or modelled on, any hardware factory program, name or manual text.

The committed files under assets/presets/ are what ships; this script writes them and
must stay in step with them. It is deterministic (no randomness, no time stamps): running
it again rewrites the same bytes, and `--check` verifies that, byte for byte, without
writing. The ctest `presets.generator_check` runs `--check`, so a preset edited by hand
must be edited here too (then run the script).

    python3 tools/presets/make_factory_presets.py           # (re)write assets/presets
    python3 tools/presets/make_factory_presets.py --check   # exit 1 if anything differs
    python3 tools/presets/make_factory_presets.py --self-test   # --check detects drift

Values are in hardware program units (docs/specs/PARAMETER_MAPPING.md). Handy
reference points of the INFERRED curves (src/dsp/params/HardwareMapping.h):
  envelope time  v -> 0.5 ms * 40000^(v/127): 40 = 14 ms, 60 = 74 ms, 80 = 0.4 s,
                 90 = 0.9 s, 100 = 2.1 s, 110 = 4.8 s, 120 = 11 s
  cutoff         v -> 20 kHz * 2^((v-164)/12): 80 = 156 Hz, 90 = 277 Hz,
                 100 = 495 Hz, 110 = 880 Hz, 120 = 1.6 kHz, 130 = 2.8 kHz
  LFO rate       v -> 0.05 Hz * 10000^(v/254): 20 = 0.1 Hz, 40 = 0.2 Hz,
                 60 = 0.44 Hz, 80 = 0.9 Hz, 100 = 1.9 Hz, 120 = 3.9 Hz
  LFO amount     1.0 (255) = +-1 octave on pitch, +-4 octaves on a filter, so
                 2-4 units of pitch wobble is a few cents ("tape" drift)
  fine           127 = 0 cents, +-127 = +-50 cents
  effect types   A: 1 BBD, 2 digital delay, 3 chorus, 4-6 phaser, 7 ring mod,
                 8-9 flanger; B also 10 hall, 11 room, 12 plate, 13 spring

Globals (master volume, stereo/mono, vintage, velocity and aftertouch curves,
oscillator quality) stay at their defaults in every factory preset, because
loading a preset sets them too.
"""
from __future__ import annotations

import argparse
import csv
import io
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUT = ROOT / "assets" / "presets"

# Every parameter in schema order (src/state/ParameterSchema.h) with its default
# (hw::HardwareValues). The render test requires each file to be exactly what
# Nocturne itself would write for its values, so this list must match the schema.
DEFAULTS = [
    ("osc1_freq", 24), ("osc1_fine", 127), ("osc1_shape", 127), ("osc1_pw", 127.5), ("osc1_level", 102),
    ("osc2_freq", 24), ("osc2_fine", 127), ("osc2_shape", 127), ("osc2_pw", 127.5), ("osc2_level", 0),
    ("sub_level", 0), ("noise_level", 0), ("lpf_cutoff", 164), ("lpf_resonance", 0), ("lpf_env_amount", 127),
    ("lpf_key_track", 0), ("hpf_cutoff", 0), ("hpf_resonance", 0), ("fenv_attack", 17), ("fenv_decay", 80),
    ("fenv_sustain", 0), ("fenv_release", 77), ("aenv_attack", 17), ("aenv_decay", 80), ("aenv_sustain", 127),
    ("aenv_release", 77), ("master_volume", 0.7), ("osc1_sync", 0), ("polymod_fenv_amt", 127),
    ("polymod_osc2_amt", 127), ("polymod_dest_freq1", 0), ("polymod_dest_shape1", 0), ("polymod_dest_pw1", 0),
    ("polymod_dest_lpf", 0), ("polymod_dest_hpf", 0), ("slop", 0), ("vintage_mode", 0), ("lfo_freq", 102),
    ("lfo_shape", 0), ("lfo_initial_amt", 0), ("lfo_dest_freq1", 0), ("lfo_dest_freq2", 0), ("lfo_dest_pw12", 0),
    ("lfo_dest_amp", 0), ("lfo_dest_lpf", 0), ("lfo_dest_hpf", 0), ("osc2_low_freq", 0), ("osc2_keyboard", 1),
    ("lfo_sync", 0), ("fx_on", 0), ("fx_a_type", 0), ("fx_a_mix", 64), ("fx_a_param1", 128), ("fx_a_param2", 64),
    ("fx_a_sync", 0), ("fx_b_type", 0), ("fx_b_mix", 64), ("fx_b_param1", 128), ("fx_b_param2", 64),
    ("fx_b_sync", 0), ("aenv_amount", 127), ("aenv_velocity", 1), ("lpf_velocity", 0), ("osc_quality", 1),
    ("hpf_env_amount", 127), ("hpf_key_track", 0), ("hpf_velocity", 0), ("distortion", 0), ("pbend_range", 2),
    ("at_amount", 127), ("at_dest_freq1", 0), ("at_dest_freq2", 0), ("at_dest_lpf", 0), ("at_dest_hpf", 0),
    ("at_dest_amp", 0), ("at_dest_lfo_amt", 0), ("glide_on", 0), ("glide_rate", 64), ("glide_mode", 0),
    ("pan_spread", 0), ("unison_on", 0), ("unison_mode", 5), ("key_mode", 5), ("stereo_mono", 0), ("vel_curve", 3),
    ("at_curve", 3), ("unison_chord_size", 0), ("unison_chord_note1", 60), ("unison_chord_note2", 60),
    ("unison_chord_note3", 60), ("unison_chord_note4", 60), ("unison_chord_note5", 60), ("unison_chord_note6", 60),
    ("chord_learn", 0), ("arp_on", 0), ("arp_mode", 0), ("arp_octaves", 0), ("clock_value", 6), ("hold", 0),
    ("seq_on", 0), ("seq_record", 0), ("seq_rest_tie", 0), ("seq_step_back", 0), ("arp_beat_sync", 0), ("bpm", 120),
]
IDS = {k for k, _ in DEFAULTS}
# Loading a preset sets these too; a factory sound must not change the user's setup.
GLOBALS = ("master_volume", "stereo_mono", "vintage_mode", "vel_curve", "at_curve", "osc_quality", "arp_beat_sync")

# Bank folder -> MASTER_PLAN §10 category and count.
BANKS = {
    "Ambient and Drone": 25,
    "Pads and Strings": 20,
    "Cinematic": 15,
    "Bass": 10,
    "Lead": 10,
    "Brass": 5,
    "Keys and Organ": 5,
    "Experimental": 10,
}

# ---------------------------------------------------------------- building blocks
# Slow pitch drift on both oscillators: the "tape" wobble of the Nocturne sound.
def wobble(rate=40, depth=3, shape=0):
    return dict(lfo_freq=rate, lfo_shape=shape, lfo_initial_amt=depth, lfo_dest_freq1=1, lfo_dest_freq2=1)


def fx(a=0, a_mix=64, a1=128, a2=64, b=0, b_mix=64, b1=128, b2=64):
    return dict(fx_on=1, fx_a_type=a, fx_a_mix=a_mix, fx_a_param1=a1, fx_a_param2=a2,
                fx_b_type=b, fx_b_mix=b_mix, fx_b_param1=b1, fx_b_param2=b2)


HALL, ROOM, PLATE, SPRING = 10, 11, 12, 13
BBD, DDL, CHORUS, PHASER1, PHASER2, PHASER3, RING, FLANGER1, FLANGER2 = 1, 2, 3, 4, 5, 6, 7, 8, 9

# Category starting points; each preset then sets its own character.
AMBIENT = dict(
    osc1_level=70, osc2_level=70, osc2_fine=134, osc1_shape=110, osc2_shape=100,
    lpf_cutoff=108, lpf_resonance=40, lpf_env_amount=150, lpf_key_track=1,
    fenv_attack=100, fenv_decay=110, fenv_sustain=70, fenv_release=108,
    aenv_attack=98, aenv_decay=105, aenv_sustain=120, aenv_release=108,
    slop=30, pan_spread=80, **wobble(), **fx(a=CHORUS, a_mix=40, a1=50, a2=60, b=HALL, b_mix=55, b1=200, b2=50),
)
PAD = dict(
    osc1_level=72, osc2_level=72, osc2_fine=133, osc1_shape=127, osc2_shape=127,
    lpf_cutoff=112, lpf_resonance=30, lpf_env_amount=155, lpf_key_track=1,
    fenv_attack=88, fenv_decay=100, fenv_sustain=80, fenv_release=98,
    aenv_attack=85, aenv_decay=100, aenv_sustain=118, aenv_release=98,
    slop=24, pan_spread=70, **wobble(rate=50, depth=2), **fx(a=CHORUS, a_mix=45, a1=70, a2=55, b=HALL, b_mix=40, b1=150, b2=45),
)
CINE = dict(
    osc1_level=74, osc2_level=70, osc2_fine=132, sub_level=30,
    lpf_cutoff=104, lpf_resonance=50, lpf_env_amount=160, lpf_key_track=1,
    fenv_attack=92, fenv_decay=108, fenv_sustain=60, fenv_release=104,
    aenv_attack=80, aenv_decay=104, aenv_sustain=115, aenv_release=104,
    slop=28, pan_spread=85, **fx(a=BBD, a_mix=30, a1=170, a2=55, b=HALL, b_mix=50, b1=210, b2=60),
)
BASS = dict(
    osc1_level=96, osc2_level=70, osc2_freq=12, sub_level=50, osc1_shape=127, osc2_shape=200,
    lpf_cutoff=86, lpf_resonance=60, lpf_env_amount=185, lpf_key_track=1,
    fenv_attack=10, fenv_decay=66, fenv_sustain=40, fenv_release=55,
    aenv_attack=8, aenv_decay=80, aenv_sustain=118, aenv_release=50,
    unison_on=1, unison_mode=0, key_mode=5, slop=10,
)
LEAD = dict(
    osc1_level=88, osc2_level=80, osc2_fine=136, osc1_shape=127, osc2_shape=127,
    lpf_cutoff=112, lpf_resonance=70, lpf_env_amount=175, lpf_key_track=2,
    fenv_attack=30, fenv_decay=80, fenv_sustain=70, fenv_release=70,
    aenv_attack=20, aenv_decay=90, aenv_sustain=120, aenv_release=72,
    unison_on=1, unison_mode=1, key_mode=4, glide_on=1, glide_rate=40, glide_mode=1, slop=16,
    lfo_freq=118, lfo_initial_amt=0, lfo_dest_freq1=1, lfo_dest_freq2=1,
    at_amount=150, at_dest_lfo_amt=1,
    **fx(a=BBD, a_mix=34, a1=175, a2=50, b=PLATE, b_mix=30, b1=120, b2=50),
)
BRASS = dict(
    osc1_level=84, osc2_level=84, osc2_fine=135, osc1_shape=127, osc2_shape=127,
    lpf_cutoff=96, lpf_resonance=36, lpf_env_amount=190, lpf_key_track=1, lpf_velocity=1,
    fenv_attack=58, fenv_decay=86, fenv_sustain=80, fenv_release=76,
    aenv_attack=46, aenv_decay=90, aenv_sustain=118, aenv_release=78,
    slop=22, pan_spread=60, **fx(a=CHORUS, a_mix=25, a1=80, a2=40, b=HALL, b_mix=30, b1=130, b2=50),
)
KEYS = dict(
    osc1_level=90, osc2_level=50, osc1_shape=60, osc2_shape=127, osc2_freq=36,
    lpf_cutoff=110, lpf_resonance=20, lpf_env_amount=170, lpf_key_track=2, lpf_velocity=1,
    fenv_attack=14, fenv_decay=88, fenv_sustain=30, fenv_release=80,
    aenv_attack=10, aenv_decay=100, aenv_sustain=40, aenv_release=84,
    slop=14, pan_spread=50, **fx(a=CHORUS, a_mix=35, a1=60, a2=50, b=ROOM, b_mix=28, b1=120, b2=60),
)
EXP = dict(
    osc1_level=80, osc2_level=70,
    lpf_cutoff=118, lpf_resonance=80, lpf_env_amount=160,
    fenv_attack=60, fenv_decay=96, fenv_sustain=50, fenv_release=96,
    aenv_attack=40, aenv_decay=100, aenv_sustain=110, aenv_release=100,
    slop=40, pan_spread=90, **fx(a=PHASER2, a_mix=50, a1=60, a2=90, b=PLATE, b_mix=45, b1=190, b2=60),
)

PRESETS: list[tuple[str, str, str, dict]] = []  # (bank, name, purpose, values)


def add(bank: str, name: str, purpose: str, base: dict, **kw):
    v = dict(base)
    v.update(kw)
    PRESETS.append((bank, name, purpose, v))


# ---------------------------------------------------------------- Ambient and Drone (25)
B = "Ambient and Drone"
add(B, "Lantern Fog", "Slow-blooming two-oscillator bed for late-night ambient intros; hold one chord for a minute", AMBIENT)
add(B, "Sodium Hum", "Static low drone under spoken word or field recordings; one key is enough", AMBIENT,
    osc2_freq=12, sub_level=40, lpf_cutoff=96, lpf_env_amount=127, aenv_attack=104, **wobble(rate=25, depth=2))
add(B, "Wet Asphalt", "Hiss-and-tone texture for rainy-street scenes; noise breathes through a slow filter LFO", AMBIENT,
    noise_level=36, osc2_level=50, lfo_freq=30, lfo_initial_amt=20, lfo_dest_lpf=1, lfo_dest_freq1=0, lfo_dest_freq2=0)
add(B, "Paper Moon", "Soft triangle drone for lullaby-like ambient; very little high end", AMBIENT,
    osc1_shape=10, osc2_shape=20, lpf_cutoff=104, lpf_resonance=10, fx_a_type=0)
add(B, "Harbor Breath", "Wind-like noise swell with a buried fifth; use as a transition riser in ambient sets", AMBIENT,
    noise_level=60, osc1_level=40, osc2_level=40, osc2_freq=31, lpf_cutoff=100, lpf_resonance=90,
    lfo_freq=22, lfo_initial_amt=30, lfo_dest_lpf=1, lfo_dest_freq1=0, lfo_dest_freq2=0)
add(B, "Dim Cathedral", "Octave-stacked drone in a long hall for sustained organ-like ambience", AMBIENT,
    osc2_freq=36, sub_level=36, lpf_cutoff=112, fx_b_param1=240, fx_b_mix=64)
add(B, "Slow Dissolve", "Pad whose filter keeps closing while held; for endings that fade into nothing", AMBIENT,
    fenv_attack=40, fenv_decay=120, fenv_sustain=0, lpf_env_amount=190, lpf_cutoff=96)
add(B, "Cassette Ghost", "Detuned, wobbling bed that sounds like a worn tape loop; background for lo-fi ambient", AMBIENT,
    osc2_fine=145, slop=70, **wobble(rate=55, depth=6), fx_a_type=BBD, fx_a_mix=36, fx_a_param1=150, fx_a_param2=70)
add(B, "Moth Wings", "Fluttering pulse-width drone; gentle motion for still images", AMBIENT,
    osc1_shape=254, osc2_shape=254, osc1_pw=90, osc2_pw=160, lfo_dest_pw12=1, lfo_freq=70, lfo_initial_amt=60,
    lfo_dest_freq1=0, lfo_dest_freq2=0, osc1_level=60, osc2_level=60)
add(B, "Sub Station", "Deep sine-like hum with sub oscillator; felt more than heard under ambient techno", AMBIENT,
    osc1_shape=0, osc2_level=0, sub_level=90, osc1_level=80, lpf_cutoff=90, lpf_resonance=0, fx_a_type=0)
add(B, "Low Tide", "Slowly surging drone, amplitude rises and falls like waves; leave a fifth held", AMBIENT,
    lfo_freq=18, lfo_initial_amt=90, lfo_dest_amp=1, lfo_dest_freq1=0, lfo_dest_freq2=0, osc2_freq=31)
add(B, "Night Bus", "Warm mid-range drone with a tired, uneven tuning; city-at-3am backdrop", AMBIENT,
    osc2_fine=118, slop=55, lpf_cutoff=104, fx_b_type=ROOM, fx_b_param1=200)
add(B, "Frost Window", "Thin, airy high drone filtered from below; place above other pads", AMBIENT,
    hpf_cutoff=96, hpf_resonance=40, osc2_freq=36, lpf_cutoff=124, osc1_level=64, osc2_level=64, fx_b_param1=230)
add(B, "Empty Platform", "Hollow two-fifths drone in a plate; minimal ambient beds", AMBIENT,
    osc2_freq=31, osc1_shape=60, osc2_shape=60, fx_b_type=PLATE, fx_b_param1=220)
add(B, "Ember Glow", "Saturated, warm drone with gentle distortion; dark ambient foundation", AMBIENT,
    distortion=30, lpf_cutoff=98, lpf_resonance=60, sub_level=30, osc1_level=60, osc2_level=60)
add(B, "Distant Radio", "Band-limited, ring-modulated drone like a far-off broadcast; texture layer", AMBIENT,
    hpf_cutoff=96, lpf_cutoff=122, osc1_level=92, osc2_level=92, aenv_attack=88, fenv_attack=88, fx_a_type=RING, fx_a_mix=40, fx_a_param1=100, fx_a_param2=40)
add(B, "Ash Garden", "Slowly phasing drone with a sweeping notch; meditative loops", AMBIENT,
    fx_a_type=PHASER1, fx_a_mix=60, fx_a_param1=20, fx_a_param2=100)
add(B, "Graphite Sky", "Grey, mid-dark drone with a resonant filter drifting by LFO; long-form ambient", AMBIENT,
    lpf_resonance=120, lfo_freq=26, lfo_initial_amt=14, lfo_dest_lpf=1)
add(B, "Snowfield", "Bright, sparkling pad with digital echoes; winter-night ambient", AMBIENT,
    lpf_cutoff=124, fx_a_type=DDL, fx_a_mix=36, fx_a_param1=190, fx_a_param2=60)
add(B, "Underpass", "Dark, rumbling noise-and-sub drone for tension under ambient scenes", AMBIENT,
    noise_level=30, sub_level=60, lpf_cutoff=88, lpf_resonance=80, osc1_level=50, osc2_level=40)
add(B, "Vapor Trail", "Rising-filter swell that never quite opens; intros and crossfades", AMBIENT,
    fenv_attack=118, fenv_sustain=127, lpf_env_amount=200, lpf_cutoff=90)
add(B, "Hollow Pines", "Woody, flanged drone with a slow sweep; forest-at-night beds", AMBIENT,
    fx_a_type=FLANGER1, fx_a_mix=40, fx_a_param1=30, fx_a_param2=80, osc1_shape=80)
add(B, "Quiet Engine", "Steady, slightly buzzing pulse drone; mechanical but calm backgrounds", AMBIENT,
    osc1_shape=254, osc1_pw=60, osc2_shape=127, osc2_freq=12, lpf_cutoff=100)
add(B, "Long Exposure", "Ultra-slow attack and release; chords smear into each other for blurred harmony", AMBIENT,
    aenv_attack=110, aenv_release=118, fx_b_param1=250, fx_b_mix=60)
add(B, "Streetlamp Halo", "Soft, fixed-pitch shimmer: Osc 2 ignores the keys and hums one note above everything",
    AMBIENT, osc2_keyboard=0, osc2_freq=48, osc2_level=40, osc1_level=74)

# ---------------------------------------------------------------- Pads and Strings (20)
B = "Pads and Strings"
add(B, "Velvet Curtain", "Classic warm two-saw pad; chordal backing for slow ballads", PAD)
add(B, "Midnight Choir", "Vowel-like pad with a resonant, gently moving filter; wordless choir layer", PAD,
    lpf_resonance=110, lpf_cutoff=104, lfo_freq=34, lfo_initial_amt=10, lfo_dest_lpf=1)
add(B, "Silk Ensemble", "Bowed-string ensemble with chorus and slow bow attack; string section sketches", PAD,
    osc1_shape=127, osc2_shape=127, osc2_fine=138, aenv_attack=80, fx_a_mix=64, fx_a_param1=90, fx_a_param2=80)
add(B, "Faded Polaroid", "Washed-out pad with tape wobble and soft highs; nostalgic chord beds", PAD,
    lpf_cutoff=104, slop=60, **wobble(rate=45, depth=5))
add(B, "Glass Arcade", "Bright pulse pad with a crisp filter; synth-pop chords at night tempo", PAD,
    osc1_shape=254, osc2_shape=254, osc1_pw=100, osc2_pw=150, lpf_cutoff=124, aenv_attack=60, lpf_env_amount=140)
add(B, "Indigo Strings", "Darker, sustained strings with a slow vibrato swell; cinematic background chords", PAD,
    lpf_cutoff=106, osc2_fine=140, **wobble(rate=112, depth=2))
add(B, "Warm Static", "Pad with a breath of noise in the attack; intimate electronic songs", PAD,
    noise_level=20, lpf_cutoff=108)
add(B, "Velour", "Soft, round triangle pad with no edges; under vocals", PAD,
    osc1_shape=30, osc2_shape=40, lpf_cutoff=110, lpf_resonance=0)
add(B, "Rain Shelter", "Phased pad that moves slowly while held; downtempo verses", PAD,
    fx_a_type=PHASER3, fx_a_mix=50, fx_a_param1=30, fx_a_param2=80)
add(B, "Old Theatre", "Thick, slightly detuned string machine with a room; retro string parts", PAD,
    osc2_fine=145, osc2_freq=36, fx_b_type=ROOM, fx_b_param1=160, fx_a_mix=60)
add(B, "Sleepwalker", "Slow, swelling pad that needs a long hold; breakdowns", PAD,
    aenv_attack=102, fenv_attack=104, aenv_release=108)
add(B, "Neon Haze", "Glowing pulse-width-modulated pad; synthwave chords", PAD,
    osc1_shape=254, osc2_shape=254, lfo_dest_pw12=1, lfo_initial_amt=50, lfo_freq=60, lfo_dest_freq1=0, lfo_dest_freq2=0)
add(B, "Upright Bow", "Single-line cello-like string with a gentle attack; solo melodies in the low register", PAD,
    osc2_level=40, osc2_freq=12, lpf_cutoff=102, aenv_attack=70, pan_spread=20, fx_a_type=0)
add(B, "Linen", "Plain, neutral pad with a short attack; fills under arrangements without colour", PAD,
    aenv_attack=60, fenv_attack=60, lpf_env_amount=140, fx_a_mix=30)
add(B, "Pale Aurora", "Airy high pad with a high-pass and long hall; top-layer shimmer", PAD,
    hpf_cutoff=90, lpf_cutoff=124, osc2_freq=36, fx_b_param1=220, fx_b_mix=55)
add(B, "Dusk Section", "Mid-register strings with a quick bow; rhythmic string stabs at slow tempo", PAD,
    aenv_attack=50, aenv_decay=96, aenv_sustain=100, aenv_release=84, fenv_attack=50)
add(B, "Cotton Fields", "Gentle sub-weighted pad; full-range chords in sparse mixes", PAD,
    sub_level=40, osc1_level=64, osc2_level=64, lpf_cutoff=106)
add(B, "Smoked Glass", "Darkened, resonant pad with distortion warmth; trip-hop chords", PAD,
    distortion=24, lpf_cutoff=100, lpf_resonance=90, osc1_level=62, osc2_level=62)
add(B, "Window Seat", "Gentle flanged pad; travelling-montage chords", PAD,
    fx_a_type=FLANGER2, fx_a_mix=36, fx_a_param1=20, fx_a_param2=60)
add(B, "Last Train Home", "Melancholic pad with an octave-up Osc 2 and BBD echoes; closing chords", PAD,
    osc2_freq=36, osc2_level=50, fx_a_type=BBD, fx_a_mix=30, fx_a_param1=190, fx_a_param2=60)

# ---------------------------------------------------------------- Cinematic (15)
B = "Cinematic"
add(B, "Opening Titles", "Wide, slowly opening low brass-string blend for title sequences", CINE)
add(B, "Rising Dread", "Filter and amp swell that climbs for seconds; tension before a reveal", CINE,
    fenv_attack=114, fenv_sustain=127, lpf_env_amount=210, lpf_cutoff=86, aenv_attack=100)
add(B, "Searchlight", "Resonant sweep from an LFO across a held chord; surveillance and pursuit scenes", CINE,
    lpf_resonance=140, lfo_freq=50, lfo_initial_amt=24, lfo_dest_lpf=1, lfo_shape=0)
add(B, "Heartbeat Pulse", "Throbbing low pulse from an amplitude LFO; hold one note under a chase scene", CINE,
    lfo_freq=80, lfo_shape=3, lfo_initial_amt=150, lfo_dest_amp=1, aenv_attack=40, sub_level=60)
add(B, "Monolith", "Massive unison stack in a long hall; single held notes for big moments", CINE,
    unison_on=1, unison_mode=3, osc1_level=64, osc2_level=56, sub_level=30, slop=60, aenv_attack=70)
add(B, "Distant Thunder", "Low noise rumble that rolls and decays; storm and impact beds", CINE,
    noise_level=80, osc1_level=40, osc2_level=0, lpf_cutoff=80, lpf_resonance=60, aenv_attack=60, aenv_decay=112,
    aenv_sustain=60, lfo_freq=30, lfo_shape=4, lfo_initial_amt=30, lfo_dest_lpf=1)
add(B, "Lost Signal", "Glitching ring-mod texture with random filter jumps; sci-fi interfaces and decay", CINE,
    fx_a_type=RING, fx_a_mix=50, fx_a_param1=160, fx_a_param2=60, lfo_freq=110, lfo_shape=4, lfo_initial_amt=20,
    lfo_dest_lpf=1)
add(B, "Aftermath", "Mournful, filtered pad with slow vibrato; after the battle", CINE,
    lpf_cutoff=100, **wobble(rate=100, depth=3), aenv_attack=90)
add(B, "Ticking Clock", "Short plucked pulses with delay repeats; countdowns and suspense", CINE,
    aenv_attack=10, aenv_decay=92, aenv_sustain=0, aenv_release=76, fenv_attack=10, fenv_decay=78, fenv_sustain=0,
    lpf_cutoff=112, lpf_env_amount=200, osc1_level=118, osc2_level=108, sub_level=0, fx_a_type=DDL, fx_a_mix=46, fx_a_param1=170, fx_a_param2=70)
add(B, "Snowglobe", "Bell-like, glassy tones in a long hall; magical or fragile moments", CINE,
    osc1_sync=1, osc2_freq=43, polymod_osc2_amt=150, polymod_dest_freq1=1, aenv_attack=10, aenv_decay=100,
    aenv_sustain=0, aenv_release=100, lpf_cutoff=124, sub_level=0)
add(B, "Wide Horizon", "Open-fifth pad that spans the stereo field; landscapes and establishing shots", CINE,
    osc2_freq=31, pan_spread=127, lpf_cutoff=110)
add(B, "Undertow", "Low drone with a slowly dragging, closing filter; underwater and sinking scenes", CINE,
    lpf_cutoff=94, fenv_attack=17, fenv_decay=118, fenv_sustain=0, lpf_env_amount=180, sub_level=50)
add(B, "Final Reel", "Bright, emotional unison-free string swell; end credits", CINE,
    lpf_cutoff=114, osc2_fine=138, aenv_attack=86, fx_a_type=CHORUS, fx_a_mix=50, fx_a_param1=70, fx_a_param2=60)
add(B, "Nightwatch", "Dark, tense cluster pad with a hint of distortion; stealth scenes", CINE,
    distortion=20, lpf_cutoff=96, lpf_resonance=80, osc2_fine=150)
add(B, "Ghost Pier", "Hollow, echoing tones with BBD feedback; haunted or empty locations", CINE,
    osc1_shape=40, osc2_shape=40, fx_a_mix=46, fx_a_param1=200, fx_a_param2=80)

# ---------------------------------------------------------------- Bass (10)
B = "Bass"
add(B, "Basement Pulse", "Round, punchy mono bass for slow electronic grooves", BASS)
add(B, "Soft Concrete", "Smooth, low-resonance sub bass for minimal ambient techno", BASS,
    osc1_shape=40, osc2_level=0, sub_level=80, lpf_cutoff=80, lpf_resonance=0, lpf_env_amount=150)
add(B, "Night Driver", "Gliding saw bass with filter snap; synthwave basslines", BASS,
    glide_on=1, glide_rate=40, glide_mode=1, lpf_resonance=90, fenv_decay=60)
add(B, "Rubber Floor", "Resonant, squelchy pluck bass; acid-tinged lines at low tempo", BASS,
    lpf_resonance=170, lpf_cutoff=80, lpf_env_amount=210, fenv_decay=60, fenv_sustain=0, osc2_level=0)
add(B, "Dark Matter", "Distorted, gritty bass with a buried sub; heavier tracks", BASS,
    distortion=40, lpf_cutoff=90, osc1_level=80, osc2_level=60, sub_level=40)
add(B, "Felt Hammer", "Dull bass pluck that rings for most of a second; muted basslines under keys", BASS,
    aenv_decay=98, aenv_sustain=0, aenv_release=72, fenv_decay=66, fenv_sustain=0, lpf_cutoff=84, lpf_resonance=30)
add(B, "Pulse Width Bass", "Hollow, pulse-width-modulated bass; funk-leaning lines", BASS,
    osc1_shape=254, osc1_pw=70, lfo_freq=60, lfo_initial_amt=40, lfo_dest_pw12=1)
add(B, "Tape Bass", "Warm bass with slight wobble and slop; lo-fi and chillhop", BASS,
    slop=40, **wobble(rate=50, depth=2), lpf_cutoff=88)
add(B, "Octave Drop", "Two oscillators an octave apart with a long glide; dramatic bass slides", BASS,
    glide_on=1, glide_rate=70, glide_mode=2, osc2_freq=0, osc2_level=60)
add(B, "Midnight Reese", "Detuned two-saw unison bass; dark drum-and-bass at half time", BASS,
    unison_mode=1, osc2_freq=24, osc2_shape=127, osc2_fine=150, osc1_level=80, osc2_level=80, sub_level=30,
    lpf_cutoff=96, lpf_env_amount=150)

# ---------------------------------------------------------------- Lead (10)
B = "Lead"
add(B, "Neon Sign", "Bright two-voice unison lead with glide; synthwave hooks", LEAD)
add(B, "Whisper Lead", "Soft triangle lead with breathy noise; delicate top lines", LEAD,
    osc1_shape=20, osc2_shape=20, noise_level=16, lpf_cutoff=116, lpf_resonance=20, unison_on=0)
add(B, "Sync Siren", "Hard-sync lead with filter-envelope sweep of Osc 1's pitch; cutting solos", LEAD,
    osc1_sync=1, osc1_freq=36, polymod_fenv_amt=180, polymod_dest_freq1=1, fenv_decay=90, unison_on=0)
add(B, "Distant Flute", "Hollow, vibrato flute-like lead; airy melodies", LEAD,
    osc1_shape=10, osc2_level=0, noise_level=10, lpf_cutoff=114, lpf_resonance=0, unison_on=0, aenv_attack=40,
    lfo_freq=116, lfo_initial_amt=2)
add(B, "Chrome Whistle", "High, thin pulse lead with echo; counter-melodies", LEAD,
    osc1_shape=254, osc2_shape=254, osc1_pw=40, osc2_pw=40, osc2_freq=36, fx_a_type=DDL, fx_a_param1=180)
add(B, "Fever Dream", "Woozy lead with heavy pitch wobble and phaser; psychedelic solos", LEAD,
    **wobble(rate=60, depth=8), fx_a_type=PHASER2, fx_a_mix=50, fx_a_param1=60, fx_a_param2=90)
add(B, "Copper Wire", "Gritty, distorted mono lead; rock-leaning lines", LEAD,
    distortion=50, unison_on=0, lpf_cutoff=110, osc1_level=76, osc2_level=70)
add(B, "Late Saxophone", "Reedy, velocity-filtered lead with soft attack; smoky jazz-noir phrases", LEAD,
    osc1_shape=200, osc2_level=40, lpf_velocity=1, lpf_cutoff=100, lpf_env_amount=190, aenv_attack=36, unison_on=0)
add(B, "Comet Tail", "Lead with long BBD echo trails; slow, spacious melodies", LEAD,
    fx_a_mix=50, fx_a_param1=210, fx_a_param2=80, fx_b_type=HALL, fx_b_param1=180)
add(B, "Hollow Square", "Plain square lead an octave up from Osc 2; chiptune-flavoured hooks", LEAD,
    osc1_shape=254, osc2_shape=254, osc2_freq=36, lpf_cutoff=124, lpf_resonance=0, unison_on=0, glide_on=0)

# ---------------------------------------------------------------- Brass (5)
B = "Brass"
add(B, "Velvet Horns", "Soft, slow-attack brass section; warm sustained chords", BRASS)
add(B, "Night Fanfare", "Brighter brass with filter bite; short stabs and fanfares", BRASS,
    fenv_attack=40, fenv_decay=80, lpf_env_amount=210, aenv_attack=30)
add(B, "Muted Trumpet", "Narrow, filtered single brass voice; solo lines in noir scenes", BRASS,
    osc2_level=0, lpf_cutoff=92, lpf_resonance=60, hpf_cutoff=60, pan_spread=0)
add(B, "Rust Brass", "Gritty brass stack with distortion; heavy chord hits", BRASS,
    distortion=40, osc1_level=70, osc2_level=70, lpf_cutoff=98)
add(B, "Low Tuba Swell", "Low, swelling brass with a sub; bass-register pads and pedal notes", BRASS,
    sub_level=50, lpf_cutoff=90, aenv_attack=70, fenv_attack=76)

# ---------------------------------------------------------------- Keys and Organ (5)
B = "Keys and Organ"
add(B, "Night Club Keys", "Mellow electric-piano-like keys with chorus; late-night chords", KEYS)
add(B, "Chapel Drawbar", "Square-wave organ with an octave above, steady sustain; gospel-tinged chords", KEYS,
    osc1_shape=254, osc2_shape=254, aenv_sustain=127, aenv_decay=80, aenv_attack=14, aenv_release=50,
    lpf_env_amount=127, fenv_sustain=127, lpf_cutoff=118, fx_a_type=PHASER1, fx_a_mix=40, fx_a_param1=80, fx_a_param2=60)
add(B, "Music Box", "Bell-like plucked keys in a hall; lullaby figures", KEYS,
    osc1_shape=0, osc2_freq=43, osc2_level=36, aenv_decay=96, aenv_sustain=0, aenv_release=96, lpf_cutoff=122,
    fx_b_type=HALL, fx_b_param1=170)
add(B, "Smoky Clav", "Resonant clavinet-like keys with a medium decay; funky comping", KEYS,
    osc1_shape=254, osc1_pw=50, osc2_level=0, lpf_resonance=100, lpf_cutoff=104, fenv_decay=74, aenv_decay=94,
    aenv_sustain=0, aenv_release=72, osc1_level=112, fx_b_mix=15)
add(B, "Toy Harpsichord", "Bright plucked keys with a ringing decay and Osc 2 a fifth up; baroque-flavoured ostinatos", KEYS,
    osc1_shape=127, osc2_freq=31, osc2_level=46, aenv_decay=96, aenv_sustain=0, aenv_release=70, lpf_cutoff=124,
    fx_a_type=0)

# ---------------------------------------------------------------- Experimental (10)
B = "Experimental"
add(B, "Broken Transmitter", "Ring-modulated, random-filtered noise and tone; glitch textures", EXP,
    noise_level=30, fx_a_type=RING, fx_a_mix=60, fx_a_param1=200, fx_a_param2=60, lfo_freq=150, lfo_shape=4,
    lfo_initial_amt=40, lfo_dest_lpf=1)
add(B, "Poly Mod Bells", "Osc 2 frequency-modulates Osc 1 for clangorous metallic bells", EXP,
    polymod_osc2_amt=180, polymod_dest_freq1=1, osc2_freq=43, osc2_level=0, osc1_level=118, aenv_attack=10, aenv_sustain=0,
    aenv_decay=100, aenv_release=100)
add(B, "Insect Choir", "Audio-rate LFO on pulse width; buzzing, chattering swarms", EXP,
    osc1_shape=254, osc2_shape=254, lfo_freq=200, lfo_initial_amt=80, lfo_dest_pw12=1)
add(B, "Slow Machine", "Osc 2 as a slow low-frequency modulator of Osc 1's shape; evolving tones", EXP,
    osc2_low_freq=1, osc2_freq=10, polymod_osc2_amt=200, polymod_dest_shape1=1, osc2_level=0)
add(B, "Metal Rain", "Hard sync with Osc 2 sweeping Osc 1; scraping, metallic lines", EXP,
    osc1_sync=1, osc1_freq=40, polymod_osc2_amt=170, polymod_dest_freq1=1, osc2_freq=12)
add(B, "Fractured Mirror", "Flanged, resonant noise hits with a ringing tail; experimental percussive textures", EXP,
    noise_level=127, osc1_level=0, osc2_level=0, aenv_attack=10, aenv_decay=104, aenv_sustain=0, aenv_release=80,
    lpf_resonance=120, lpf_cutoff=132, fx_a_type=FLANGER2, fx_a_mix=60, fx_a_param1=100, fx_a_param2=100)
add(B, "Spring Junkyard", "Plucked tones crashing into a spring reverb; industrial ambience", EXP,
    aenv_attack=10, aenv_decay=98, aenv_sustain=0, aenv_release=88, osc1_level=118, osc2_level=108, sub_level=40, fx_b_type=SPRING, fx_b_mix=60, fx_b_param1=200)
add(B, "Wavering Signal", "Random-stepped pitch and filter; sample-and-hold computer burbles", EXP,
    lfo_freq=130, lfo_shape=4, lfo_initial_amt=30, lfo_dest_freq1=1, lfo_dest_lpf=1)
add(B, "Self Oscillation", "Filter on the edge of self-oscillation, driven by noise; whistling tones", EXP,
    osc1_level=20, osc2_level=0, noise_level=30, lpf_resonance=235, lpf_cutoff=114, lpf_key_track=2)
add(B, "Tidal Phase", "Two detuned pulses with slow phaser and delay; hypnotic loops", EXP,
    osc1_shape=254, osc2_shape=254, osc2_fine=160, fx_a_type=PHASER3, fx_a_param1=10, fx_b_type=HALL, fx_b_param1=200)


# ---------------------------------------------------------------- output
def fmt(v) -> str:
    """The number as Nocturne's own writer prints it (formatFloatExact) for the
    integers and short decimals used here."""
    if isinstance(v, bool):
        v = int(v)
    if float(v).is_integer():
        return str(int(v))
    s = f"{v:.6f}".rstrip("0").rstrip(".")
    return s


def file_name(name: str) -> str:
    # PresetLibrary::fileNameFor for the plain ASCII names used here.
    bad = '/\\:*?"<>|'
    s = "".join("_" if (ord(c) < 0x20 or ord(c) == 0x7F or c in bad) else c for c in name).strip(". ")
    return (s or "Preset") + ".nocturnepreset"


def text_for(name: str, values: dict) -> str:
    unknown = set(values) - IDS
    if unknown:
        raise SystemExit(f"{name}: unknown parameter(s) {sorted(unknown)}")
    for g in GLOBALS:
        if g in values:
            raise SystemExit(f"{name}: factory presets keep the global {g} at its default")
    lines = ["NOCTURNE-PRESET 3", f"name {name}"]
    for pid, default in DEFAULTS:
        lines.append(f"{pid} {fmt(values.get(pid, default))}")
    lines.append("seq_length 0")
    return "\n".join(lines) + "\n"


def build(out: pathlib.Path = OUT) -> dict[pathlib.Path, str]:
    files: dict[pathlib.Path, str] = {}
    names = set()
    for bank, name, purpose, values in PRESETS:
        if name.lower() in names:
            raise SystemExit(f"duplicate name {name}")
        names.add(name.lower())
        files[out / bank / file_name(name)] = text_for(name, values)
    counts = {b: sum(1 for p in PRESETS if p[0] == b) for b in BANKS}
    if counts != BANKS:
        raise SystemExit(f"category counts {counts} differ from MASTER_PLAN §10 {BANKS}")
    buf = io.StringIO()
    w = csv.writer(buf, lineterminator="\n")
    w.writerow(["bank", "file", "name", "purpose", "auditioned"])
    for bank, name, purpose, _ in PRESETS:
        w.writerow([bank, file_name(name), name, purpose, "UNVERIFIED (not human-auditioned)"])
    files[out / "MANIFEST.csv"] = buf.getvalue()
    return files


def run(*args: str) -> int:
    """This script in a fresh interpreter (as ctest runs it); returns its exit code."""
    return subprocess.run([sys.executable, "-I", str(pathlib.Path(__file__).resolve()), *args],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode


def self_test() -> int:
    """`--check` must fail on drift: a changed value, CRLF line ends, a stray preset,
    a missing preset. Works on a temporary copy; the real folder is not touched."""
    failures = []
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp) / "presets"
        if run("--root", str(root)) != 0 or run("--check", "--root", str(root)) != 0:
            print("self-test: a fresh write does not pass --check")
            return 1
        victim = root / "Ambient and Drone" / "Lantern Fog.nocturnepreset"
        original = victim.read_bytes()
        drifts = {
            "a value edited by hand": lambda: victim.write_bytes(original.replace(b"\nlpf_cutoff 108\n", b"\nlpf_cutoff 109\n")),
            "CRLF line ends": lambda: victim.write_bytes(original.replace(b"\n", b"\r\n")),
            "a missing preset": lambda: victim.unlink(),
            "a stray preset": lambda: (root / "Bass" / "Stray.nocturnepreset").write_bytes(original),
        }
        for what, drift in drifts.items():
            drift()
            if run("--check", "--root", str(root)) != 1:
                failures.append(what)
            (root / "Bass" / "Stray.nocturnepreset").unlink(missing_ok=True)
            victim.write_bytes(original)
    for f in failures:
        print("self-test: --check does not detect", f)
    if not failures:
        print("self-test: --check detects every drift")
    return 1 if failures else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true", help="verify the folder matches, byte for byte; write nothing")
    ap.add_argument("--root", type=pathlib.Path, default=OUT, help="preset folder (default assets/presets)")
    ap.add_argument("--self-test", action="store_true", help="check that --check detects drift (temporary folder)")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    out = args.root.resolve()
    files = build(out)
    existing = {p for p in out.rglob("*") if p.is_file() and (p.suffix == ".nocturnepreset" or p.name == "MANIFEST.csv")}
    if args.check:
        # Bytes, not text: CRLF line ends or a BOM are drift too.
        bad = [str(p.relative_to(out)) for p, t in files.items() if not p.is_file() or p.read_bytes() != t.encode("utf-8")]
        bad += [str(p.relative_to(out)) + " (not generated)" for p in existing - set(files)]
        for b in bad:
            print("differs:", b)
        return 1 if bad else 0
    for p in existing - set(files):
        p.unlink()
    for p, t in files.items():
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(t.encode("utf-8"))
    print(f"wrote {len(files) - 1} presets in {len(BANKS)} banks + MANIFEST.csv")
    return 0


if __name__ == "__main__":
    sys.exit(main())
