#!/usr/bin/env python3
"""Owner ear check (giants): a 41 s stereo WAV of every giant sound at the game's own mix levels.

Same approach as ear_check_r20.py: the game-ready clips in assets/audio/sfx and the numbers in src/audio/Audio.cpp
(kMap dB per event, Sfx / Voice bus gain 1.0, master 0.9, then the master peak limiter 0.89 + tanh soft clip). One-shots
are heard close up (no distance attenuation). The radiation pool loop uses its envelope (0.4 s rise, last 3 s fade) and
the level of a Colossus sac pool (intensity 1.2). The rifle shot (0 s) and the HE bomb blast (38 s) are level references.
usage: python3 tools/audio/ear_check_giants.py [out.wav]   (default docs/review/ws-d/giants_mix.wav)
Timeline (s): 0 rifle shot | 0.6-3.2 Hulk walking (a strike every 0.85 s) | 3.4-5.4 Behemoth walking (4-beat, 0.65 s) |
  6.3 8.6 Colossus walking (2.3 s) | 10.0 Hulk roar | 11.4 Behemoth roar | 14.1 Colossus roar | 17.8 Hulk slam |
  18.8 Behemoth slam | 20.8 Colossus stomp | 23.6 sac burst + radiation pool loop (6 s) | 24.4 24.9 25.4 drips |
  25.9 26.2 26.5 rifle rounds hit a giant | 27.0 Hulk death fall | 28.7 Behemoth death fall | 31.6 Colossus core burst |
  34.4 Colossus death fall | 38.0 HE bomb blast (reference)
"""
import os, sys, wave
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dsp as D

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SFX = f"{ROOT}/assets/audio/sfx"
SR = 48000
T = 41.0
master = 0.9
N = int(T * SR)
# kMap dB (src/audio/Audio.cpp)
KDB = dict(rifle_shot=-2, bomb_blast=-2, giant_step_hulk=-4, giant_step_behemoth=-3, giant_step_colossus=-3,
           giant_roar_hulk=-1, giant_roar_behemoth=-2, giant_roar_colossus=-1, giant_slam_hulk=-3, giant_slam_behemoth=-2,
           giant_slam_colossus=-1, giant_fall_hulk=-3, giant_fall_behemoth=-2, giant_fall_colossus=-1, giant_sac_burst=-2,
           giant_drip=-8, giant_hit=-6, giant_core_burst=-2, giant_pool=-4)


def clip(cat, name, var=0):
    return D.load(f"{SFX}/{cat}/{name}_{var}.ogg").astype(np.float32)


def db(x): return 10 ** (x / 20)


def placed(x, t, gain):
    y = np.zeros((N, 2), np.float32)
    i = int(t * SR); n = min(len(x), N - i)
    y[i:i + n] = x[:n] * gain * master
    return y


def g(name, intensity=1.0): return db(KDB[name]) * intensity


elems = []   # (label, t0, t1, stereo signal)
def add(label, t0, t1, y): elems.append((label, t0, t1, y))


def one(label, cat, name, t, var=0, dur=None, pan=0.0, intensity=1.0):
    x = clip(cat, name, var)
    if pan: x = D.pan(x, pan)
    add(label, t, t + (dur or len(x) / SR), placed(x, t, g(name, intensity)))


one("rifle shot (reference)", "weapons", "rifle_shot", 0.0, dur=0.6)
for label, name, t0, step, n in [("Hulk walking (4 strikes)", "giant_step_hulk", 0.6, 0.85, 4),
                                 ("Behemoth walking (4-beat gait)", "giant_step_behemoth", 3.4, 0.65, 4),
                                 ("Colossus walking (2 strikes)", "giant_step_colossus", 6.3, 2.3, 2)]:
    y = np.zeros((N, 2), np.float32)
    for k in range(n): y += placed(D.pan(clip("giants", name, k % 4), [-0.25, 0.25][k % 2]), t0 + step * k, g(name))
    add(label, t0, t0 + step * (n - 1) + 1.0, y)
one("Hulk roar", "giants", "giant_roar_hulk", 10.0)
one("Behemoth roar", "giants", "giant_roar_behemoth", 11.4)
one("Colossus roar", "giants", "giant_roar_colossus", 14.1)
one("Hulk slam", "giants", "giant_slam_hulk", 17.8)
one("Behemoth slam", "giants", "giant_slam_behemoth", 18.8)
one("Colossus stomp", "giants", "giant_slam_colossus", 20.8)
one("sac burst", "giants", "giant_sac_burst", 23.6)
pool = clip("giants", "giant_pool", 0)
dur = 6.0; k = int(dur * SR)
loop = np.concatenate([pool] * (k // len(pool) + 1))[:k]
te = np.arange(k) / SR
env = (np.minimum(1.0, te / 0.4) * np.clip((dur - te) / 3.0, 0, 1))[:, None]
add("radiation pool loop (6 s, Colossus sac)", 23.6, 29.6, placed((loop * env).astype(np.float32), 23.6, g("giant_pool", 1.2)))
y = np.zeros((N, 2), np.float32)
for i, t in enumerate([24.4, 24.9, 25.4]): y += placed(D.pan(clip("giants", "giant_drip", i), [-0.3, 0.2, 0.0][i]), t, g("giant_drip"))
add("drips x3", 24.4, 25.8, y)
y = np.zeros((N, 2), np.float32)
for i, t in enumerate([25.9, 26.2, 26.5]): y += placed(clip("giants", "giant_hit", i), t, g("giant_hit"))
add("hits on a giant x3 (rifle rounds)", 25.9, 26.8, y)
one("Hulk death fall", "giants", "giant_fall_hulk", 27.0)
one("Behemoth death fall", "giants", "giant_fall_behemoth", 28.7)
one("Colossus core burst", "giants", "giant_core_burst", 31.6)
one("Colossus death fall", "giants", "giant_fall_colossus", 34.4)
one("HE bomb blast (reference)", "explosions", "bomb_blast", 38.0)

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

path = sys.argv[1] if len(sys.argv) > 1 else f"{ROOT}/docs/review/ws-d/giants_mix.wav"
os.makedirs(os.path.dirname(path), exist_ok=True)
with wave.open(path, "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())
print(path, f"{T:.0f} s stereo, peak {np.abs(y).max():.2f}")


def dbfs(x): return 20 * np.log10(np.sqrt((x.astype(np.float64) ** 2).mean()) + 1e-12)


def lowshare(x):   # energy share below 150 Hz (how much of it is the grounded low layer)
    m = x.mean(1).astype(np.float64); s = np.abs(np.fft.rfft(m)) ** 2; f = np.fft.rfftfreq(len(m), 1 / SR)
    return s[f < 150].sum() / (s.sum() + 1e-12)


print(f"{'element (isolated, before the limiter)':42s} {'t0':>5s} {'t1':>5s} {'RMS dBFS':>9s} {'peak dBFS':>9s} {'<150Hz':>7s} | {'mix RMS':>8s}")
for label, a_, b_, e in elems:
    s = e[int(a_ * SR):int(b_ * SR)]; sm = y[int(a_ * SR):int(b_ * SR)]
    print(f"{label:42s} {a_:5.1f} {b_:5.1f} {dbfs(s):9.1f} {20 * np.log10(np.abs(s).max() + 1e-12):9.1f} {lowshare(s):7.2f} | {dbfs(sm):8.1f}")
