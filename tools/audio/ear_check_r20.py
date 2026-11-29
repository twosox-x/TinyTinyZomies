#!/usr/bin/env python3
"""Owner ear check (R20): a ~30 s stereo WAV of every new R20 sound at the game's own mix levels.

Same approach as ear_check_mix.py: the game-ready clips in assets/audio/sfx and the numbers in src/audio/Audio.cpp
(kMap dB per event, Sfx / Voice bus gain 1.0, master 0.9, then the master peak limiter 0.89 + tanh soft clip).
One-shots are heard close up (no distance attenuation), like the R18 check. The bomber flyover is rendered the way the
engine moves it: it starts 150 m out at 22 m altitude, travels at 32 m/s straight over the listener; distance falloff
1 / (1 + (d / ref)^2) with ref = 10 + 0.5 x camera height (40 m), pan, distance lowpass 18 kHz / (1 + d / 3 ref) and the
doppler rate 343 / (343 + v_radial). The fire pool loop uses its envelope (0.6 s rise, last 5 s burn down).
A rifle shot (0 s) and the car explosion (18 s) are level references; the squad MG (4.6 s) shows the turret MG is distinct.
usage: python3 tools/audio/ear_check_r20.py [out.wav]   (default docs/review/ws-d/r20_mix.wav)
Timeline (s): 0 rifle shot | 1.0 turret MG burst (7 rounds, 0.12 s) | 2.6 burst (8 rounds) | 4.6 squad MG (reference) |
  6.0 runner shriek | 7.0-8.6 two runners' footfalls | 9.2 runner shriek (2nd variant) | 10-26 bomber flyover (overhead at
  ~14.7) | 13.4 13.6 13.8 bomb whistles -> 15.0 15.2 15.4 HE bomb blasts (+ debris rain) | 18 car explosion + fire whoosh
  (reference) | 20.0 whistle -> 21.6 incendiary impact + fire pool (8 s)
"""
import os, sys, wave
import numpy as np
from scipy import signal
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dsp as D

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SFX = f"{ROOT}/assets/audio/sfx"
SR = 48000
T = 30.0
master = 0.9
N = int(T * SR)


def clip(cat, name, var=0):
    return D.load(f"{SFX}/{cat}/{name}_{var}.ogg").astype(np.float32)


def db(x): return 10 ** (x / 20)


def placed(x, t, gain):
    y = np.zeros((N, 2), np.float32)
    i = int(t * SR); n = min(len(x), N - i)
    y[i:i + n] = x[:n] * gain * master
    return y


# each element is rendered on its own (for the RMS table) and summed into the mix
elems = []   # (label, t0, t1, stereo signal)
def add(label, t0, t1, y): elems.append((label, t0, t1, y))


add("rifle shot (reference)", 0.0, 0.6, placed(clip("weapons", "rifle_shot", 0), 0.0, db(-2)))
y = np.zeros((N, 2), np.float32)
for k in range(7): y += placed(clip("weapons", "turret_mg", k % 4), 1.0 + 0.12 * k, db(-4))
add("turret MG burst 7 rounds", 1.0, 2.2, y)
y = np.zeros((N, 2), np.float32)
for k in range(8): y += placed(clip("weapons", "turret_mg", (k + 2) % 4), 2.6 + 0.12 * k, db(-4))
add("turret MG burst 8 rounds", 2.6, 3.9, y)
add("squad MG burst (reference)", 4.6, 5.5, placed(clip("weapons", "mg_sustained", 0), 4.6, db(-2)))
add("runner shriek", 6.0, 6.9, placed(clip("zombies", "runner_shriek", 0), 6.0, db(-1)))
y = np.zeros((N, 2), np.float32)
for k in range(6):
    y += placed(D.pan(clip("zombies", "runner_step", k % 6), -0.4), 7.0 + 0.27 * k, db(-6))
    y += placed(D.pan(clip("zombies", "runner_step", (k + 3) % 6), 0.4), 7.13 + 0.27 * k, db(-6))
add("runner footfalls (2 runners)", 7.0, 8.6, y)
add("runner shriek (variant 2)", 9.2, 10.1, placed(clip("zombies", "runner_shriek", 2), 9.2, db(-1)))

# bomber flyover: the engine's travelling voice (distance, pan, lowpass, doppler)
fl = clip("abilities", "bomber_flyover", 0).mean(1)
t0f, camH = 10.0, 40.0
ref = 10 + 0.5 * camH
n = len(fl)
tt = np.arange(n) / SR
pz = -150.0 + 32.0 * tt                        # along the run; the listener at the origin, 22 m below the plane
d = np.sqrt(pz ** 2 + 22.0 ** 2)
vr = 32.0 * pz / d
rate = np.clip(343.0 / (343.0 + vr), 0.75, 1.33)
pos = np.cumsum(rate); keep = pos < n - 2
pos = pos[keep]; i0 = pos.astype(np.int64); fr = (pos - i0).astype(np.float32)
src = fl[i0] * (1 - fr) + fl[i0 + 1] * fr
m = len(src); dd = d[:m]; zz = pz[:m]
g = 1.0 / (1.0 + (dd / ref) ** 2)
cut = 18000.0 / (1.0 + dd / (3 * ref))
out = np.zeros(m, np.float32); z = 0.0
a = 1 - np.exp(-2 * np.pi * np.minimum(cut, 20000.0) / SR)
for k in range(m):                              # one-pole lowpass with the moving cutoff, as in Audio.cpp
    z += a[k] * (src[k] - z); out[k] = z
pan = np.clip(zz / np.maximum(dd, 0.5), -1, 1) * 0.6 * np.minimum(1.0, dd / 6.0)   # passes from one side to the other
ang = (pan + 1) * np.pi / 4
st = np.stack([out * g * np.cos(ang) * 1.4142, out * g * np.sin(ang) * 1.4142], 1).astype(np.float32)
add("bomber flyover (16 s, overhead ~14.7 s)", t0f, t0f + m / SR, placed(st, t0f, db(2)))

y = np.zeros((N, 2), np.float32)
for k in range(3): y += placed(clip("abilities", "bomb_whistle", k), 13.4 + 0.2 * k, db(2))
add("bomb whistles x3", 13.4, 15.2, y)
y = np.zeros((N, 2), np.float32)
for k in range(3): y += placed(D.pan(clip("explosions", "bomb_blast", k), [-0.4, 0, 0.4][k]), 15.0 + 0.2 * k, db(-2))
y += placed(clip("explosions", "debris_rain", 0), 15.4, db(-2) * 0.9)
add("HE bomb blasts x3 + debris rain", 15.0, 18.0, y)
y = placed(clip("explosions", "car_explosion", 0), 18.0, db(0)) + placed(clip("explosions", "fire_whoosh", 0), 18.0, db(-4) * 0.8)
add("car explosion + fire whoosh (reference)", 18.0, 20.0, y)
add("bomb whistle (incendiary)", 20.0, 21.6, placed(clip("abilities", "bomb_whistle", 1), 20.0, db(2)))
add("incendiary impact", 21.6, 23.6, placed(clip("explosions", "incendiary_whoosh", 0), 21.6, db(-2)))
pool = clip("abilities", "fire_pool", 0)
dur = 8.0; k = int(dur * SR)
loop = np.resize(pool, (k, 2)) if len(pool) >= k else np.concatenate([pool] * (k // len(pool) + 1))[:k]
te = np.arange(k) / SR
env = (np.minimum(1.0, te / 0.6) * np.clip((dur - te) / 5.0, 0, 1))[:, None]
add("fire pool loop (8 s burn)", 21.6, 29.6, placed((loop * env).astype(np.float32), 21.6, db(-3)))

mix = np.sum([e[3] for e in elems], axis=0)

# master limiter (fast attack, 150 ms release) + tanh, as in Audio.cpp
pk = np.abs(mix).max(1)
env_l = 1.0; rel = 1.0 / (0.15 * SR)
gl = np.empty(N, np.float32)
for i, p in enumerate(pk):
    w = 0.89 / p if p > 0.89 else 1.0
    env_l = w if w < env_l else env_l + (1.0 - env_l) * rel
    gl[i] = env_l
y = np.tanh(mix * gl[:, None])

path = sys.argv[1] if len(sys.argv) > 1 else f"{ROOT}/docs/review/ws-d/r20_mix.wav"
os.makedirs(os.path.dirname(path), exist_ok=True)
with wave.open(path, "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())
print(path, f"{T:.0f} s stereo, peak {np.abs(y).max():.2f}")


def dbfs(x): return 20 * np.log10(np.sqrt((x.astype(np.float64) ** 2).mean()) + 1e-12)


print(f"{'element (isolated, before the limiter)':44s} {'t0':>5s} {'t1':>5s} {'RMS dBFS':>9s} {'peak dBFS':>9s} | {'mix RMS':>8s}")
for label, a_, b_, e in elems:
    s = e[int(a_ * SR):int(b_ * SR)]; sm = y[int(a_ * SR):int(b_ * SR)]
    print(f"{label:44s} {a_:5.1f} {b_:5.1f} {dbfs(s):9.1f} {20 * np.log10(np.abs(s).max() + 1e-12):9.1f} | {dbfs(sm):8.1f}")
fe = [e for e in elems if e[0].startswith("bomber")][0][3]
tc = t0f + 150.0 / 32.0
for a_, b_, lab in [(t0f, t0f + 2.0, "flyover first 2 s (150-90 m out)"), (tc - 1.0, tc + 1.0, "flyover 2 s around overhead")]:
    s = fe[int(a_ * SR):int(b_ * SR)]
    print(f"{lab:44s} {a_:5.1f} {b_:5.1f} {dbfs(s):9.1f} {20 * np.log10(np.abs(s).max() + 1e-12):9.1f}")
