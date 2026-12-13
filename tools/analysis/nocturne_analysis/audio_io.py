# SPDX-License-Identifier: AGPL-3.0-only
"""WAV input/output (scipy.io.wavfile: PCM 8/16/24/32-bit and 32/64-bit float,
which covers nocturne_render's 32-bit float stereo output)."""
from __future__ import annotations

import numpy as np
from scipy.io import wavfile


def clip_level(dtype) -> float:
    """Smallest |sample| (after load_wav scaling) that counts as full scale
    for a WAV sample type: 1.0 for float; the largest positive code for
    integer PCM (int32 uses 1 - 2^-23 so that 24-bit files, which scipy
    returns left-justified in int32, are covered too)."""
    dtype = np.dtype(dtype)
    if dtype.kind == "f":
        return 1.0
    if dtype == np.uint8:
        return 127.0 / 128.0
    if dtype == np.int32:
        return 1.0 - 2.0 ** -23
    if dtype.kind == "i":
        return float(np.iinfo(dtype).max) / float(-np.iinfo(dtype).min)
    raise ValueError(f"unsupported WAV sample type {dtype}")


def load_wav(path) -> tuple[np.ndarray, int]:
    """Read a WAV file. Returns (samples, sample_rate); samples are float64 in
    [-1, 1) with shape (n,) for mono or (n, channels)."""
    x, sr, _ = load_wav_info(path)
    return x, sr


def load_wav_info(path) -> tuple[np.ndarray, int, dict]:
    """Like load_wav, plus {"sample_type", "clip_level"} (see clip_level)."""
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
    return x, int(sr), {"sample_type": str(data.dtype), "clip_level": clip_level(data.dtype)}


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
