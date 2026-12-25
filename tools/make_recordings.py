#!/usr/bin/env python3
"""Turns the recordings named in CREDITS.md into src/core/recordings.cpp.

    make_recordings.py <folder>     with pipe_open.wav, pipe_boxed.wav, street.wav, cabin.wav, garage.wav
                                    and tunnel.wav in it

Needs numpy, scipy and ffmpeg. The build does not need this: it is here to show what was done to them.
"""
import subprocess
import sys
from pathlib import Path

import numpy as np
from scipy.signal import butter, sosfilt

RATE = 32000
folder = Path(sys.argv[1])


def read(name):
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', folder / name, '-ac', '1', '-ar', str(RATE), '-f', 'f32le', '-'],
                         capture_output=True, check=True).stdout
    return np.frombuffer(raw, np.float32).astype(float)


def even(sound, octaves):
    """Takes out how bright the whole recording is, so that the engine keeps its own balance, and leaves
    the notes and gaps in it. Without a change of phase nothing would stay sharp at the start, so it gets
    the least one that fits."""
    size = 1 << 16
    f = np.fft.rfftfreq(size, 1 / RATE)
    power = np.abs(np.fft.rfft(sound, size)) ** 2
    total = np.concatenate([[0], np.cumsum(power)])
    low = np.clip((f * 2 ** (-octaves / 2) / f[1]).astype(int), 0, len(f) - 1)
    high = np.clip((f * 2 ** (octaves / 2) / f[1]).astype(int) + 1, 1, len(f))
    broad = (total[high] - total[low]) / (high - low)
    wanted = np.log(1 / np.sqrt(broad + broad.max() * 1e-5))
    ripple = np.fft.irfft(wanted)
    ripple[1:size // 2] *= 2
    ripple[size // 2 + 1:] = 0
    least = np.exp(np.fft.rfft(ripple))
    return np.fft.irfft(np.fft.rfft(sound, 2 * size) * np.interp(np.arange(size + 1) / 2, np.arange(len(least)), least.real)
                        + 1j * np.fft.rfft(sound, 2 * size) * np.interp(np.arange(size + 1) / 2, np.arange(len(least)), least.imag))[:len(sound)]


def cut(sound, seconds, half, above):
    """From the bang on, dying away in time. Half is how long until half of the rest is gone.

    The low notes are left to the engine alone. Played twice they would weaken each other at some speeds
    and not at others, which sounds chopped up while the revs fall."""
    high = butter(4, above, 'high', fs=RATE, output='sos')
    sound = sosfilt(high, sound)
    top = np.argmax(np.abs(sound))
    start = top - np.argmax(np.abs(sound[top::-1]) < 0.05 * abs(sound[top]))
    sound = sound[start:start + int(seconds * RATE)]
    t = np.arange(len(sound)) / RATE
    sound = sosfilt(high, sound * 0.5 ** (t / half))
    sound[-RATE // 100:] *= np.linspace(1, 0, RATE // 100)
    return sound


made = {}
for name, seconds, half in (('pipe_open', 0.16, 0.018), ('pipe_boxed', 0.16, 0.018)):
    made[name] = cut(even(read(name + '.wav'), 1.5), seconds, half, 250)
    made[name] /= np.sqrt(np.sum(made[name] ** 2))
for name, seconds, half, above in (('street', 0.24, 1, 600), ('cabin', 0.12, 1, 250),
                                   ('garage', 0.24, 1, 600), ('tunnel', 0.24, 1, 600)):
    sound = cut(even(read(name + '.wav'), 2), seconds, half, above)
    # Next to the sound that came straight at the microphone, which was a metre and a half away.
    made[name] = sound / np.sqrt(np.sum(sound[:RATE // 1000] ** 2))

text = ['// Made by tools/make_recordings.py. Where the recordings come from is in CREDITS.md.',
        '#include "recordings.hpp"', '', 'namespace ngen {', '']
for name, sound in made.items():
    top = np.abs(sound).max()
    numbers = [str(int(v)) for v in np.round(sound / top * 32767)]
    text.append(f'static const int16_t {name}[] = {{')
    line = '\t'
    for n in numbers:
        if len(line) + len(n) > 118:
            text.append(line)
            line = '\t'
        line += n + ','
    text += [line, '};', '']
    print(f'{name}: {len(sound)} samples, peak {top:.3f}')
for name, sound in made.items():
    text.append(f'const Recording {name.upper()}{{ {name}, sizeof {name} / sizeof {name}[0], {np.abs(sound).max() / 32767:.8g}f }};')
text += ['', '} // namespace ngen', '']
(Path(__file__).parent.parent / 'src/core/recordings.cpp').write_text('\n'.join(text))
