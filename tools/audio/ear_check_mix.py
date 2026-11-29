#!/usr/bin/env python3
"""Owner ear check (R18): a ~30 s WAV of the Humvee / generator sounds at the game's own mix levels.

Uses the game-ready clips in assets/audio/sfx and the same numbers as src/audio/Audio.cpp:
  kMap dB per event, Sfx bus gain 1.0, master 0.9, engine loop base 0.28 + 0.37 x load and pitch 0.82 + 0.55 x load
  (load smoothed over 0.4 s), generator loop base 0.5, then the master peak limiter (0.89) + tanh soft clip.
The listener stands right next to the vehicle (no distance attenuation / lowpass), a rifle shot is included as a
level reference. usage: python3 tools/audio/ear_check_mix.py [out.wav]   (default docs/review/ws-d/r18_mix.wav)
Timeline (s):  0 rifle shot (reference) | 1.5 door open, 2.3 door close, 3 engine start | 4.5-9 idle | 9-15 rev up
  to flat out | 12.5 13.1 13.6 14.4 run-overs (splat + thump) | 15.5 ram (car) | 16-19 slow down, 19.5 door open,
  20.3 engine stop | 22-30 generator hum (fades in / out)
"""
import os, sys, wave
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dsp as D

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SFX = f"{ROOT}/assets/audio/sfx"
SR = 48000
T = 30.0
out = np.zeros(int(T * SR), np.float32)
master = 0.9

def clip(cat, name, var=0):
    return D.load(f"{SFX}/{cat}/{name}_{var}.ogg").mean(axis=1).astype(np.float32)

def db(x): return 10 ** (x / 20)

def put(x, t, gain):
    i = int(t * SR); n = min(len(x), len(out) - i)
    out[i:i + n] += x[:n] * gain * master

# one-shots (kMap dB)
put(clip("weapons", "rifle_shot", 0), 0.0, db(-2))
put(clip("vehicles", "veh_door_open", 0), 1.5, db(-6))
put(clip("vehicles", "veh_door_close", 0), 2.3, db(-5))
put(clip("vehicles", "veh_engine_start", 0), 3.0, db(-3))
for k, t in enumerate([12.5, 13.1, 13.6, 14.4]):
    put(clip("zombies", "gore_splat", k % 4), t, db(-2) * 1.2)     # VehicleRunOver, intensity 1.2
    put(clip("weapons", "impact_metal", k % 3), t, db(-8) * 0.5)   # thump on the bull bar
put(clip("supply", "container_land", 0), 15.5, db(-9) * 1.2)      # VehicleRam at ~10 m/s (release balance: -9 dB, x1.2 max)
put(clip("weapons", "impact_metal", 1), 15.5, db(-8) * 1.2)
put(clip("vehicles", "veh_door_open", 1), 19.5, db(-6))
put(clip("vehicles", "veh_engine_stop", 0), 20.3, db(-3))

# engine loop: load curve -> pitch (resampled) + level, smoothed like updateEngines()
eng = clip("vehicles", "veh_engine", 0)
t0, t1 = 3.6, 20.4
n = int((t1 - t0) * SR)
tt = np.arange(n) / SR + t0
want = np.interp(tt, [3.6, 4.5, 9.0, 12.0, 15.5, 16.0, 19.0, 20.4], [0.0, 0.15, 0.15, 1.0, 1.0, 0.7, 0.15, 0.0])
a = 1 - np.exp(-1 / (0.4 * SR))
load = np.empty(n, np.float32); L = 0.0
for i in range(n):
    L += (want[i] - L) * a; load[i] = L
rate = 0.82 + 0.55 * load
pos = np.cumsum(rate) % (len(eng) - 1)
i0 = pos.astype(np.int64); fr = (pos - i0).astype(np.float32)
loop = eng[i0] + (eng[(i0 + 1) % len(eng)] - eng[i0]) * fr
env = np.clip((tt - t0) / 0.3, 0, 1) * np.clip((t1 - tt) / 0.3, 0, 1)
put((loop * (0.28 + 0.37 * load) * env).astype(np.float32), t0, 1.0)

# generator hum
gen = clip("structures", "gen_run", 0)
g0, g1 = 22.0, 30.0
m = int((g1 - g0) * SR)
g = np.resize(gen, m)
genv = np.clip((np.arange(m) / SR) / 1.0, 0, 1) * np.clip(((g1 - g0) - np.arange(m) / SR) / 1.0, 0, 1)
put((g * 0.5 * genv).astype(np.float32), g0, 1.0)

# master limiter (fast attack, 150 ms release) + tanh, as in Audio.cpp
env_l = 1.0; rel = 1.0 / (0.15 * SR)
y = np.empty_like(out)
for i, s in enumerate(out):
    pk = abs(s); w = 0.89 / pk if pk > 0.89 else 1.0
    env_l = w if w < env_l else env_l + (1.0 - env_l) * rel
    y[i] = np.tanh(s * env_l)

path = sys.argv[1] if len(sys.argv) > 1 else f"{ROOT}/docs/review/ws-d/r18_mix.wav"
with wave.open(path, "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())
print(path, f"{T:.0f} s, peak {np.abs(y).max():.2f}")
