# SPDX-License-Identifier: AGPL-3.0-only
"""WAV input/output (scipy.io.wavfile: PCM 8/16/24/32-bit and 32/64-bit float,
which covers nocturne_render's 32-bit float stereo output)."""
from __future__ import annotations

import numpy as np
from scipy.io import wavfile


def load_wav(path) -> tuple[np.ndarray, int]:
    """Read a WAV file. Returns (samples, sample_rate); samples are float64 in
    [-1, 1) with shape (n,) for mono or (n, channels)."""
    sr, data = wavfile.read(str(path))
    if data.dtype.kind == "f":
        x = data.astype(np.float64)
    elif data.dtype == np.uint8:
        x = (data.astype(np.float64) - 128.0) / 128.0
    elif data.dtype.kind == "i":
        # scipy returns 24-bit PCM left-justified in int32, so int32 full scale is right for both.
        x = data.astype(np.float64) / float(-np.iinfo(data.dtype).min)
    else:
        raise ValueError(f"unsupported WAV sample type {data.dtype}")
    return x, int(sr)


def write_wav(path, x, sr: int, dtype: str = "float32") -> None:
    """Write samples (n,) or (n, channels) in [-1, 1] as float32 (default) or int16."""
    x = np.asarray(x, dtype=np.float64)
    if dtype == "float32":
        wavfile.write(str(path), int(sr), x.astype(np.float32))
    elif dtype == "int16":
        wavfile.write(str(path), int(sr), np.clip(np.round(x * 32768.0), -32768, 32767).astype(np.int16))
    else:
        raise ValueError("dtype must be 'float32' or 'int16'")


def as_mono(x) -> np.ndarray:
    """Average channels: (n, ch) -> (n,). 1-D input is returned as float64."""
    x = np.asarray(x, dtype=np.float64)
    if x.ndim == 1:
        return x
    if x.ndim == 2:
        return x.mean(axis=1)
    raise ValueError("expected (n,) or (n, channels) samples")
