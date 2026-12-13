# SPDX-License-Identifier: AGPL-3.0-only
"""Nocturne audio analysis toolkit (NOC-QA-001, #61).

Offline analysis of WAV files and Nocturne renders: spectra, STFT, f0, pitch
drift, harmonics/THD/THD+N, amplitude envelopes, impulse/frequency response,
stereo correlation and Markdown/JSON/CSV reports.

Evidence: everything this package produces describes synthetic signals or
renders of the Nocturne model, so reports carry the project tag UNVERIFIED
(they say nothing verified about Prophet-6 hardware) and never MEASURED
(see docs/qa/ANALYSIS_TOOLKIT.md).
"""

from .audio_io import as_mono, clip_level, load_wav, load_wav_info, write_wav
from .distortion import harmonic_fit, harmonic_levels_db, thd, thd_n
from .envelope import amplitude_envelope, attack_time, decay_time, envelope_summary, fit_exponential_decay
from .pitch import cents, drift_stats, estimate_f0, note_name, pitch_track
from .response import (cutoff_frequency, exp_sweep, frequency_response, impulse_response, resonance_peak,
                       transfer_function)
from .report import analyze, analyze_file, to_csv, to_json, to_markdown
from .spectrum import log_spectral_distance, magnitude_spectrum, peak_frequency, spectral_centroid, stft, to_db
from .stereo import stereo_correlation

__all__ = [
    "amplitude_envelope", "analyze", "analyze_file", "as_mono", "clip_level", "load_wav_info", "attack_time", "cents", "cutoff_frequency",
    "decay_time", "drift_stats", "envelope_summary", "estimate_f0", "exp_sweep", "fit_exponential_decay",
    "frequency_response", "harmonic_fit", "harmonic_levels_db", "impulse_response", "load_wav",
    "log_spectral_distance", "magnitude_spectrum", "note_name", "peak_frequency", "pitch_track",
    "resonance_peak", "spectral_centroid", "stereo_correlation", "stft", "thd", "thd_n", "to_csv", "to_db",
    "to_json", "to_markdown", "transfer_function", "write_wav",
]
