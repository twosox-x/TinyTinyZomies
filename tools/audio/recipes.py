"""Sound recipes for Tiny Tiny Zombies ("Night of the Mini Dead" miniature treatment).

Each recipe builds one sound from recorded CC0 sources. The same recipe runs twice:
  MINI=True  -> miniaturised (the design),
  MINI=False -> "original": identical edit / layering but no pitch, speed, EQ or room treatment (A/B reference).

Miniature rules, per category (not just "pitch everything up"):
  weapons     tape x1.6-1.9 (transient + body up), hp 160-200 Hz, +3 dB presence, the full-size outdoor tail
              is cut and replaced by a tight 60-80 ms tabletop room.
  explosions  tape x1.4-1.5 for the crack / body, plus a controlled low layer = the ORIGINAL lowpassed at
              100-120 Hz at original pitch (-12 dB single, -3 dB chain reaction) so big events stay grounded.
  zombies     rubberband pitch x1.3 (tempo x1.08), keeps the gnarl; hordes = many layered voices plus, when
              large, a pitched-down lowpassed copy for the collective roar.
  voices      rubberband pitch x1.42 tempo x1.14 (squeaky, slightly sped up, still intelligible).
  foley       tape x1.5-1.8, hp, tiny room.
  ambience    gentler (x1.2-1.4), everything far is lowpassed.
  UI          non-diegetic: not miniaturised (only trimmed / levelled).
"""
import glob, os
import numpy as np
import dsp as D
from dsp import SR

RAW = os.environ.get("TTZ_AUDIO_RAW", "raw")
MINI = True
USED = {}          # pack -> set(files), filled while building (for the manifest)
CUR_ID = None


def S(pack, name):
    """Resolve a source file by pack slug prefix + basename (substring) and load it."""
    c = [p for p in glob.glob(f"{RAW}/{pack}*/**/*", recursive=True)
         if os.path.basename(p).startswith(name) and p.lower().endswith((".wav", ".ogg", ".flac", ".mp3")) and "__MACOSX" not in p]
    c = sorted(c, key=lambda p: (not p.endswith((".wav", ".flac")), len(p)))
    if not c: raise FileNotFoundError(f"{pack}/{name}")
    p = c[0]
    slug = p[len(RAW) + 1:].split("/")[0]
    USED.setdefault(slug, {}).setdefault(os.path.relpath(p, f"{RAW}/{slug}"), set()).add(CUR_ID)
    return p


def L(pack, name, start=None, dur=None):
    return D.load(S(pack, name), start, dur)


def ev(pack, name, i=0, **kw):
    e = D.events(L(pack, name), **kw)
    return e[i % len(e)]


# ---- treatment helpers (no-ops when MINI is False) -------------------------------------------
def T(x, k): return D.tape(x, k) if MINI else x


def P(x, r, tempo=1.0): return D.pitch(x, r, tempo) if MINI else x


def HP(x, f): return D.hp(x, f) if MINI else x


def LPm(x, f): return D.lp(x, f) if MINI else x


def EQ(x, f, g, q=1.0): return D.peq(x, f, g, q) if MINI else x


def ROOM(x, rt=0.07, wet=0.18): return D.room(x, rt, wet) if MINI else x


def CUT(x, dur, fade=0.08): return D.cut(x, dur, fade) if MINI else x


def LOW(orig, f=110, g=-12):
    """Controlled low-end layer for big events: original pitch, lowpassed."""
    return D.lp(orig, f, 4) * D.db(g) if MINI else orig * 0


def jit(a=0.06): return 1 + (D.RNG.random() * 2 - 1) * a


# ---- category processors ---------------------------------------------------------------------
def gun(x, k=1.7, tail=0.33, h=180):
    x = D.autotrim(x)
    y = T(x, k * jit(0.04)); y = HP(y, h); y = EQ(y, 3500, 3, 0.8); y = CUT(y, tail, 0.12)
    return ROOM(y, 0.07, 0.2)


def foley(x, k=1.6, h=150, rt=0.06, wet=0.16):
    x = D.autotrim(x)
    return ROOM(HP(T(x, k * jit()), h), rt, wet)


def voice(x):
    x = D.autotrim(x, -40)
    y = P(x, 1.42 * jit(0.03), 1.14); y = HP(y, 220); y = EQ(y, 4000, 3, 0.9)
    return ROOM(y, 0.05, 0.12)


def zvoice(x, r=1.32):
    x = D.autotrim(x, -40)
    y = P(x, r * jit(0.05), 1.08); y = HP(y, 140); y = EQ(y, 2500, 2, 0.7)
    return ROOM(y, 0.07, 0.15)


def boom(x, k=1.45, low=-12, tail=1.6):
    x = D.autotrim(x)
    y = T(x, k * jit(0.04)); y = HP(y, 70); y = CUT(y, tail, 0.5); y = ROOM(y, 0.12, 0.2)
    lo = LOW(x, 110, low)[:int(tail * 1.6 * SR)]
    return D.mix([(y, 0, 0), (D.fadeout(lo.copy(), 0.6), 0, 0)])


def amb(x, k=1.25, h=200):
    return HP(T(x, k), h)


# ---- sources (names) -------------------------------------------------------------------------
FA = "the-free-firearm"
ZOMB = [f"zombie-{i}." for i in range(1, 25)]
KEN = "voiceover-pack-40"


def kv(line):  # Kenney male war voice line
    c = [p for p in glob.glob(f"{RAW}/{KEN}*/**/{line}.ogg", recursive=True) if "Male" in p or "male" in p]
    p = sorted(c, key=lambda p: ("Female" in p, p))[0]
    slug = p[len(RAW) + 1:].split("/")[0]
    USED.setdefault(slug, {}).setdefault(os.path.relpath(p, f"{RAW}/{slug}"), set()).add(CUR_ID)
    return D.load(p)


# ---- recipes ---------------------------------------------------------------------------------
R = []


def recipe(id, cat, title, desc, nvar=3, target=-16, mode="max"):
    def deco(fn):
        R.append(dict(id=id, cat=cat, title=title, desc=desc, nvar=nvar, target=target, mode=mode, fn=fn))
        return fn
    return deco


# WEAPONS -------------------------------------------------------------------------------------
@recipe("rifle_shot", "Weapons", "Rifle shot", "Single rifle shot: AR-15 / SKS / AK recordings, tape x1.7, tail cut, tabletop room.", 4, -13)
def _(v):
    src = [("D_32P", 0), ("U_14P", 0), ("C_28P", 0), ("D_32P", 1)][v]
    return gun(ev(FA, src[0], src[1]))


@recipe("rifle_burst", "Weapons", "Rifle burst", "3-5 round burst (AK-47 short burst), tape x1.65.", 3, -13)
def _(v):
    return gun(ev(FA, ["C_29P", "C_29P", "G_33P"][v], v), 1.65, 0.75)


@recipe("mg_sustained", "Weapons", "MG sustained fire", "Long bursts (PPSh, Carl Gustav M45), tape x1.5 - heavier than the rifle, small low layer.", 3, -12)
def _(v):
    x = D.autotrim(ev(FA, ["P_34P", "G_35P", "C_27P"][v], 0, gap=0.2))
    y = gun(x, 1.5, 2.2, 140)
    return D.mix([(y, 0, 0), (LOW(x, 140, -16)[:len(y)], 0, 0)])


@recipe("sniper_suppressed", "Weapons", "Suppressed sniper", "Silenced shots (EmoPreben) x1.25 + tiny bolt cycle (equipment clicks).", 3, -17)
def _(v):
    shot = gun(L("silencers", f"Silencers - {[1, 4, 7][v]}."), 1.25, 0.3, 200)
    bolt = foley(ev("equipment-clicks-iii", "", 2 + v), 1.4)
    return D.mix([(shot, 0, 0), (bolt, 0.42, -6)])


@recipe("carbine_shot", "Weapons", "Engineer carbine", "Lighter carbine pop (Ruger Mk III .22 / Walther PPQ), tape x1.85.", 3, -15)
def _(v):
    return gun(ev(FA, ["R_35P", "X_39P", "R_35P"][v], v), 1.85, 0.25, 220)


@recipe("reload", "Weapons", "Reload", "Mag out / mag in / charge (gun reload recordings), tape x1.45.", 3, -20)
def _(v):
    files = sorted(os.path.basename(p) for p in glob.glob(f"{RAW}/gun-reload-sounds/*") if not os.path.isdir(p))
    x = L("gun-reload-sounds", files[v % len(files)])
    return foley(x, 1.45, 200)


@recipe("empty_click", "Weapons", "Empty click", "Dry-fire click, tape x1.5.", 3, -22)
def _(v):
    return foley(ev("equipment-clicks-ii", "", v * 3) if v else L("war-on-water", "gunempty"), 1.5, 300)


@recipe("impact_flesh", "Weapons", "Impact: flesh", "Wet bullet hits (qubodup splats / meat), tape x1.6, 0.25 s.", 4, -18)
def _(v):
    x = L("8-wet", f"impactsplat0{v + 1}") if v < 3 else L("impact", "qubodupImpactMeat01")
    return CUT(foley(x, 1.6), 0.3)


@recipe("impact_metal", "Weapons", "Impact: car metal", "Cast-iron and sheet-metal pings, tape x1.7.", 3, -19)
def _(v):
    x = L("33-metal", f"cast iron clangs - Marker #{[3, 12, 21][v]}.")
    return CUT(foley(x, 1.7, 300), 0.35)


@recipe("impact_concrete", "Weapons", "Impact: concrete", "Stone hit / chip, tape x1.7.", 3, -19)
def _(v):
    x = L("impact", "qubodupImpactStone") if v == 0 else ev("different-steps", "stone01", v)
    return CUT(foley(x, 1.7 + 0.15 * v, 250), 0.25)


@recipe("impact_wood", "Weapons", "Impact: wood", "Wood impacts (35 wooden cracks/hits), tape x1.6.", 3, -19)
def _(v):
    return CUT(foley(L("35-wooden", f"impactwood0{[2, 5, 8][v]}"), 1.6), 0.3)


# FLAMETHROWER --------------------------------------------------------------------------------
def gas(dur, k=1.15):
    return D.stretch_loop(amb(D.autotrim(L("compressed-gas-leak", "compressed_gas_leak_0")), k, 150), dur)


def fire(dur, k=1.3, start=3.0):
    return amb(L("fireplace-sound-loop", "fire", start, dur * k + 0.2), k, 250)[:int(dur * SR)]


@recipe("flame_ignite", "Flamethrower", "Ignite", "Flare ignition + catching fire, tape x1.3.", 3, -16)
def _(v):
    a = foley(L("flare-ignition", ""), 1.3 * jit(), 150)
    b = foley(L("catching-fire", ""), 1.2, 150)
    return D.mix([(a, 0, 0), (b, 0.05 + 0.05 * v, -3)])


@recipe("flame_roar", "Flamethrower", "Roar (loop)", "Pressurised gas jet x1.15 layered with fire roar x1.3; low-mid kept so it feels dangerous.", 2, -15)
def _(v):
    g = gas(4.0); f = fire(4.0, 1.3, 3 + 7 * v)
    return D.loopify(D.mix([(g, 0, -2), (f, 0, 0)]), 0.5)


@recipe("flame_stop", "Flamethrower", "Stop", "Jet cut-off: roar tail + steam hiss puff.", 2, -17)
def _(v):
    g = D.fadeout(D.mix([(gas(0.6), 0, -2), (fire(0.6), 0, 0)]), 0.5)
    h = foley(L("steam-release", f"steam hisses - Marker #{v + 1}."), 1.3, 300)
    return D.mix([(g, 0, 0), (CUT(h, 0.6, 0.3), 0.35, -6)])


@recipe("flame_pilot", "Flamethrower", "Pilot light (loop)", "Quiet gas hiss + small flicker.", 1, -26, "int")
def _(v):
    return D.loopify(D.mix([(LPm(gas(5.0), 4000), 0, -6), (fire(5.0, 1.5, 12), 0, -10)]), 0.5)


@recipe("corpse_fire", "Flamethrower", "Corpse fire crackle (loop)", "Fireplace crackle x1.4 + crackling, small and spitty.", 2, -24, "int")
def _(v):
    a = fire(6.0, 1.4, 5 + 9 * v)
    b = D.stretch_loop(amb(L("fire-crackling", ""), 1.3, 300), 6.0)
    return D.loopify(D.mix([(a, 0, 0), (b, 0, -4)]), 0.6)


@recipe("burning_puddle", "Flamethrower", "Burning puddle (loop)", "Low flame + bubbling fuel.", 1, -24, "int")
def _(v):
    a = fire(6.0, 1.2, 18)
    b = amb(D.stretch_loop(L("40-cc0-water", "loop_bubbles_1"), 6.0 * 1.3), 1.3, 150)[:6 * SR]
    return D.loopify(D.mix([(a, 0, 0), (b, 0, -8)]), 0.6)


# EXPLOSIONS ----------------------------------------------------------------------------------
BOOMS = [("explosions-4", "explosion1_0"), ("explosion-0", "explosion"), ("war-on-water", "boatexplode"),
         ("war-on-water", "shipexplode"), ("battle-at-sea", "ship_destroyed_short")]


@recipe("car_explosion", "Explosions", "Car explosion", "Crack + body tape x1.45, tight room, controlled low layer (-12 dB) at original pitch.", 4, -11)
def _(v):
    p, n = BOOMS[v]
    return D.mix([(boom(L(p, n)), 0, 0), (foley(L("glass-break", ""), 1.6, 300), 0.03, -10)])


def debris(dur=2.5, n=22, k=1.8):
    parts = []
    srcs = [("100-cc0-metal", "metal_falling_01"), ("100-cc0-metal", "wood_falling_02"), ("35-wooden", "impactwood1"),
            ("33-metal", "cast iron clangs - Marker #1"), ("different-steps", "gravel")]
    for i in range(n):
        p, s = srcs[i % len(srcs)]
        e = ev(p, s, i)
        x = CUT(foley(e, k * jit(0.15), 300), 0.25)
        t = (D.RNG.random() ** 1.6) * dur
        parts.append((D.pan(x, D.RNG.random() * 1.6 - 0.8), 0.15 + t, -6 - 10 * t / dur - D.RNG.random() * 6))
    return D.mix(parts)


@recipe("chain_explosion", "Explosions", "Chain reaction", "4-5 car blasts cascading + debris rain; the low layer is raised to -3 dB here - deep impact reserved for chains.", 2, -9)
def _(v):
    parts, t = [], 0.0
    for i in range(5):
        p, n = BOOMS[(i + v) % len(BOOMS)]
        x = L(p, n)
        parts.append((D.pan(boom(x, 1.45, -3), [-0.5, 0.3, -0.1, 0.6, -0.7][i]), t, -2 * i * 0.5))
        t += 0.28 + 0.25 * D.RNG.random()
    parts.append((debris(3.0, 30), 0.2, -2))
    return D.mix(parts)


@recipe("fire_whoosh", "Explosions", "Fire whoosh", "Swish + flare + gas burst - the fireball after a car blows.", 3, -15)
def _(v):
    sw = foley(L("swishes", f"swish-{[2, 6, 10][v]}."), 1.0 if not MINI else 0.9, 80)
    fl = foley(L("flare-ignition", ""), 1.1, 120)
    return D.mix([(sw, 0, 0), (fl, 0.02, -3), (D.fadeout(fire(1.2, 1.2, 10), 0.8), 0.05, -4)])


@recipe("debris_rain", "Explosions", "Debris rain", "Tiny metal / wood / gravel bits pattering down, tape x1.8.", 2, -18)
def _(v):
    return debris(2.5, 26)


# ZOMBIES -------------------------------------------------------------------------------------
@recipe("zombie_idle", "Zombies", "Idle groans", "Recorded zombie moans (artisticdude, darsycho, antumdeluge, EmoPreben), pitch x1.32 - squeaky but still gross.", 8, -19)
def _(v):
    if v < 6: x = L("zombies-sound-pack", ZOMB[[0, 3, 7, 11, 15, 19][v]])
    elif v == 6: x = L("zombie-moans-01", "")
    else: x = L("undead-moans", "")
    return zvoice(x)


@recipe("zombie_aggro", "Zombies", "Aggro", "Snarling yells (arcadeparty) pitch x1.3.", 4, -17)
def _(v):
    return zvoice(L("zombie-skeleton", f"zombieYell{[1, 3, 6, 9][v]}."), 1.3)


def attack(hit, v):
    z = zvoice(L("zombies-sound-pack", ZOMB[[2, 9, 17][v]]), 1.35)
    z = CUT(z, 0.6, 0.2)
    return D.mix([(hit, 0, 0), (z, 0.0, -6), (hit, 0.32, -3)])


@recipe("zattack_flesh", "Zombies", "Attack: flesh", "Bite + rip + grunt.", 3, -17)
def _(v):
    hit = CUT(foley(D.mix([(L("rpg-sound-pack", ["bite-small.", "bite-small2", "bite-small3"][v]), 0, 0),
                           (L("8-wet", f"impactsplat0{v + 4}"), 0.02, -4)]), 1.5), 0.35)
    return attack(hit, v)


@recipe("zattack_wood", "Zombies", "Attack: wood", "Fists on planks / doors.", 3, -17)
def _(v):
    return attack(CUT(foley(L("35-wooden", f"impactwood1{v + 3}"), 1.5), 0.3), v)


@recipe("zattack_metal", "Zombies", "Attack: metal", "Banging on car / container metal.", 3, -17)
def _(v):
    return attack(CUT(foley(L("33-metal", f"cast iron clangs - Marker #{[5, 15, 25][v]}."), 1.6, 200), 0.35), v)


@recipe("zattack_sandbag", "Zombies", "Attack: sandbags", "Dull thumps on sacks.", 3, -18)
def _(v):
    hit = CUT(foley(D.mix([(L("50-rpg", ["dropLeather", "handleSmallLeather", "cloth4"][v]), 0, 0),
                           (L("fantozzi", ["Fantozzi-SandL1", "Fantozzi-SandR2", "Fantozzi-SandL3"][v]), 0, -2)]), 1.4), 0.3)
    return attack(hit, v)


def horde(n, dur=12.0, seed=0, spread=1.0):
    D.seed(1000 + n + seed)
    parts = []
    srcs = ZOMB + ["zombieYell"]
    for i in range(n):
        if i % 7 == 6: x = L("zombie-skeleton", f"zombieYell{1 + i % 10}.")
        else: x = L("zombies-sound-pack", ZOMB[i % 24])
        x = D.autotrim(x, -40)
        x = T(x, 1.25 + 0.3 * D.RNG.random()) if MINI else x
        x = HP(x, 140)
        g = -6 - 10 * D.RNG.random() - 10 * np.log10(max(n, 1) / 4)
        parts.append((D.pan(x, (D.RNG.random() * 2 - 1) * spread), D.RNG.random() * dur, g))
    y = D.mix(parts, dur + 1.0)
    # wrap the overhang into the head so the loop is seamless
    tail = y[int(dur * SR):]; y = y[:int(dur * SR)].copy(); y[:len(tail)] += tail
    return ROOM(y, 0.09, 0.2)[:int(dur * SR)]


@recipe("horde_small", "Zombies", "Horde: small (loop)", "~10 individual squeaky voices layered - what a street group sounds like close up.", 1, -20, "int")
def _(v):
    return horde(10)


@recipe("horde_medium", "Zombies", "Horde: medium (loop)", "~40 voices - individual growls start to merge.", 1, -18, "int")
def _(v):
    return horde(40, seed=1)


@recipe("horde_large", "Zombies", "Horde: swarm roar (loop)", "~150 voices + collective low roar (pitched-down lowpassed copy) - thousands from above.", 1, -16, "int")
def _(v):
    y = horde(150, seed=2)
    if MINI:
        roar = D.lp(D.tape(y, 0.72), 900, 2)[:len(y)]
        roar = np.concatenate([roar, roar])[:len(y)]
        y = D.lp(y, 5500) + roar * D.db(-4)
    return y


@recipe("zombie_death", "Zombies", "Death", "Death gurgles (arcadeparty) pitch x1.3 + small splat.", 4, -17)
def _(v):
    z = zvoice(L("zombie-skeleton", f"zombieDeath{v + 1}."), 1.3)
    return D.mix([(z, 0, 0), (CUT(foley(L("fly-swatter", ["flyswatter.", "flyswatter2", "flyswatter3", "flyswatter4"][v]), 1.5), 0.3), 0.1, -8)])


@recipe("zombie_reanimate", "Zombies", "Reanimation", "Wet slime squelch + a groan fading in - a corpse getting back up.", 3, -18)
def _(v):
    sl = foley(L("40-cc0-water", f"slime_0{v + 2}"), 1.3)
    g = D.fadein(zvoice(L("zombies-sound-pack", ZOMB[[4, 13, 21][v]]), 1.25), 0.4)
    bones = foley(L("100-cc0-metal", "wood_squeak_01"), 1.8, 300)
    return D.mix([(sl, 0, 0), (bones, 0.15, -8), (g, 0.35, -2)])


@recipe("roof_fall", "Zombies", "Roof fall + splat", "Falling whoosh + short scream-groan + wet crunch landing.", 3, -15)
def _(v):
    sw = foley(L("swishes", f"swish-{[3, 7, 11][v]}."), 0.8 if MINI else 1.0, 100)
    z = CUT(zvoice(L("zombie-skeleton", f"zombieYell{[2, 5, 8][v]}."), 1.4), 0.5, 0.2)
    land = D.mix([(foley(L("8-wet", f"impactsplat0{[1, 3, 6][v]}"), 1.3), 0, 0),
                  (foley(L("35-wooden", f"crack0{v + 2}"), 1.6, 200), 0.0, -6),
                  (LOW(D.autotrim(L("thwack", f"thwack-0{v + 1}")), 120, -10), 0, 0)])
    return D.mix([(z, 0, -3), (sw, 0.1, -4), (land, 0.75, 0)])


@recipe("gore_splat", "Zombies", "Gore splat", "Wet squish impacts (qubodup / fly swatter), tape x1.4.", 4, -17)
def _(v):
    x = L("8-wet", f"impactsplat0{v + 5}") if v < 3 else L("ripping-into-meat", "")
    return CUT(foley(x, 1.4), 0.6)


# SOLDIERS ------------------------------------------------------------------------------------
def steps(srcs, n, spacing, k, gear=False, j=0.06):
    parts, t = [], 0.0
    for i in range(n):
        p, s = srcs[i % len(srcs)]
        x = CUT(foley(ev(p, s, i), k * jit(0.05), 300, 0.04, 0.1), 0.2, 0.05)
        parts.append((x, t, -1.5 * (i % 2)))
        if gear and i % 2 == 0:
            parts.append((CUT(foley(ev("rpg-sound-pack", ["chainmail1", "chainmail2"][i // 2 % 2], i), 1.7, 400), 0.25), t + 0.02, -12))
        t += spacing * (1 + (D.RNG.random() * 2 - 1) * j)
    return D.mix(parts)


STONE = [("fantozzi", f"Fantozzi-Stone{s}") for s in ["L1", "R1", "L2", "R2", "L3", "R3"]]
SAND = [("fantozzi", f"Fantozzi-Sand{s}") for s in ["L1", "R1", "L2", "R2", "L3", "R3"]]
LEAF = [("different-steps", "leaves01"), ("different-steps", "leaves02")]
GRAV = [("different-steps", "gravel")]


@recipe("steps_asphalt_walk", "Soldiers", "Footsteps: asphalt walk", "Stone steps x1.75, quick tiny cadence.", 2, -24)
def _(v): return steps(STONE[v:] + STONE[:v], 6, 0.36 if MINI else 0.5, 1.75)


@recipe("steps_asphalt_run", "Soldiers", "Footsteps: asphalt run", "Running + gear jingle.", 2, -22)
def _(v): return steps(STONE[v:] + STONE[:v], 8, 0.21 if MINI else 0.3, 1.8, True)


@recipe("steps_grass", "Soldiers", "Footsteps: grass", "Soft sand / leaf steps x1.7.", 2, -26)
def _(v): return steps((SAND + LEAF)[v:] + (SAND + LEAF)[:v], 6, 0.36 if MINI else 0.5, 1.7)


@recipe("steps_gravel_roof", "Soldiers", "Footsteps: gravel roof", "Gravel crunch x1.7.", 2, -24)
def _(v): return steps(GRAV, 6, 0.36 if MINI else 0.5, 1.7 + 0.1 * v)


@recipe("squad_march", "Soldiers", "Many soldiers moving (loop)", "~40 soldiers' steps + gear layered: the hectic miniature patter of a big squad push.", 1, -22, "int")
def _(v):
    parts = []
    for s in range(40):
        D.seed(500 + s)
        x = steps(STONE + GRAV, 10, 0.22 if MINI else 0.3, 1.75, s % 3 == 0, 0.12)
        parts.append((D.pan(x, D.RNG.random() * 2 - 1), D.RNG.random() * 3.0, -8 - D.RNG.random() * 8))
    y = D.mix(parts, 6.0)
    return D.loopify(y, 0.8)


@recipe("gear_rattle", "Soldiers", "Gear rattle", "Chainmail / belt / keys / buckle clicks x1.7 - webbing and kit.", 4, -24)
def _(v):
    x = [L("rpg-sound-pack", "chainmail1"), L("50-rpg", "beltHandle1"), L("100-cc0-metal", "keys_03"), L("50-rpg", "clothBelt")][v]
    return foley(x, 1.7, 300)


VO = dict(contact=["war_target_engaged", "war_look_out"], orders=["war_go_go_go", "war_cover_me", "war_suppressing_fire", "war_get_down", "war_hold", "war_fire_in_the_hole"],
          ammo=["war_reloading", "war_call_for_backup", "war_cover_me"])


@recipe("vo_contact", "Soldiers", "Callout: contact", "\"Target engaged!\" / \"Look out!\" (Kenney voiceover, CC0) pitch x1.42, tempo x1.14.", 2, -15)
def _(v): return voice(kv(VO["contact"][v]))


@recipe("vo_orders", "Soldiers", "Orders", "\"Go go go!\", \"Cover me!\", \"Suppressing fire!\", \"Get down!\", \"Hold!\", \"Fire in the hole!\".", 6, -15)
def _(v): return voice(kv(VO["orders"][v]))


@recipe("vo_ammo", "Soldiers", "Asking for ammo", "\"Reloading!\" / \"Call for backup!\" - NOTE: no CC0 recording of the word \"Ammo!\" found yet.", 3, -15)
def _(v): return voice(kv(VO["ammo"][v]))


@recipe("vo_kill", "Soldiers", "Celebrating kills", "\"Target destroyed!\", \"Gotcha!\", cheer, \"Oh alright!\".", 4, -15)
def _(v):
    x = [kv("war_target_destroyed"), L("gotcha", ""), L("cheers", ""), L("oh-alright", "")][v]
    return voice(x)


@recipe("vo_panic", "Soldiers", "Panic", "R16: male yells only (arcadeparty humanYell, \"Come on, let's run!\"); the pleading lines that read as a screaming girl were removed. Played rarely.", 3, -17)
def _(v):
    x = [L("come-on-lets-run", ""), L("zombie-skeleton", "humanYell2"), L("zombie-skeleton", "humanYell4")][v]
    return D.cut(voice(x), 2.2, 0.3)

@recipe("vo_hurt", "Soldiers", "Hurt", "Pain grunts (qubodup strain/hurt) pitch x1.42.", 4, -16)
def _(v): return voice(L("15-vocal", f"slightscream-{[1, 4, 8, 12][v]:02d}"))


@recipe("vo_death", "Soldiers", "Death", "Death cries (arcadeparty humanDeath, grunts of male death).", 3, -16)
def _(v):
    x = [L("zombie-skeleton", "humanDeath1"), L("zombie-skeleton", "humanDeath2"), ev("grunts-male", "", 3)][v]
    return voice(x)


@recipe("radio_chirp", "Soldiers", "Radio chirp", "Radio squelch + static burst, band-limited 300 Hz-3 kHz.", 3, -20)
def _(v):
    x = L("war-on-water", f"radiomsg{v + 1}")
    s = L("static", "", 3 + v * 4, 0.25)
    y = D.mix([(D.cut(D.autotrim(x), 1.1, 0.15), 0, 0), (D.fadeout(D.fadein(s, 0.01), 0.1), 0, -12)])
    y = foley(y, 1.25, 300) if MINI else y
    return D.lp(D.hp(y, 300), 3200) if MINI else y


# SUPPLY --------------------------------------------------------------------------------------
@recipe("plane_flyover", "Supply", "Plane flyover", "Prop-plane pass tape x1.35 (toy-like RC buzz) with pan sweep, low layer -12 dB keeps it big.", 2, -16)
def _(v):
    x = L("war-on-water", ["airplane1", "paratroopersplane"][v])
    y = HP(T(x, 1.35), 100)
    if MINI:
        n = len(y); p = np.linspace(-1, 1, n); a = (p + 1) * np.pi / 4
        m = y.mean(1); y = np.stack([m * np.cos(a), m * np.sin(a)], 1).astype(np.float32) * 1.41
        y = D.mix([(y, 0, 0), (LOW(x, 110, -12)[:n], 0, 0)])
    return D.fadein(D.fadeout(y, 1.5), 1.0)


@recipe("chute_deploy", "Supply", "Parachute deploy", "Fabric snap: swish + heavy cloth x1.4.", 3, -18)
def _(v):
    return D.mix([(foley(L("swishes", f"swish-{[1, 5, 9][v]}."), 1.2, 150), 0, 0), (foley(L("rpg-sound-pack", "cloth-heavy"), 1.4), 0.08, -1)])


@recipe("chute_flutter", "Supply", "Parachute flutter (loop)", "Cloth rustle looped with a 9 Hz flap tremolo.", 1, -26, "int")
def _(v):
    parts = [foley(L("202-more", f"Cloth_0{i}"), 1.3) for i in range(1, 8)]
    y = D.stretch_loop(np.concatenate(parts), 5.0)
    return D.loopify(D.tremolo(y, 9, 0.5) if MINI else y, 0.4)


@recipe("crate_thud", "Supply", "Crate landing", "Wooden crate thud x1.3 + small low layer (-8 dB).", 3, -15)
def _(v):
    x = [L("thwack", "thwack-03"), L("tree-chop", ""), L("100-cc0-metal", "wood_slam_02")][v]
    x = D.autotrim(x)
    return D.mix([(CUT(foley(x, 1.3), 0.7), 0, 0), (D.fadeout(LOW(x, 120, -8)[:int(0.6 * SR)].copy(), 0.3), 0, 0),
                  (foley(ev("different-steps", "gravel", v), 1.6, 300), 0.03, -10)])


@recipe("container_land", "Supply", "Container heavy landing", "Steel slam x1.2 + metal debris + strong low layer (-3 dB): the one supply sound with real weight.", 2, -12)
def _(v):
    x = D.autotrim(L("100-cc0-metal", ["metal_slam_01", "metal_falling_02"][v]))
    thump = D.autotrim(L("muffled-distant", ""))
    return D.mix([(foley(x, 1.2, 80, 0.1), 0, 0), (LOW(thump, 100, -3)[:int(1.2 * SR)], 0, 0),
                  (CUT(foley(L("33-metal", "cast iron clangs - Marker #8."), 1.4), 0.5), 0.04, -6),
                  (debris(1.0, 8, 1.8), 0.1, -8)])


# ENGINEERING ---------------------------------------------------------------------------------
@recipe("sledgehammer", "Engineering", "Sledgehammer", "Metal hammering hits (bart workshop / rubberduck) x1.5.", 3, -18)
def _(v):
    x = [ev("68-workshop", "workshop - metal hammering.", 0), ev("100-cc0-metal", "hammer_02", 0), ev("68-workshop", "workshop - low hammering", 1)][v]
    return CUT(foley(x, 1.5), 0.6)


@recipe("shovel", "Engineering", "Shovel", "Shovel dig + gravel scoop x1.5.", 3, -19)
def _(v):
    return D.mix([(foley(L("shovel-sound", ""), 1.4 * jit()), 0, 0), (foley(ev("different-steps", "gravel", v + 2), 1.6), 0.05, -5)])


@recipe("cutting_torch", "Engineering", "Cutting torch (loop)", "Gas jet x1.4 + continuous spark crackle.", 1, -20, "int")
def _(v):
    g = gas(4.0, 1.4)
    s = D.stretch_loop(amb(L("electricity-sound", "continuousspark"), 1.2, 400), 4.0)
    return D.loopify(D.mix([(g, 0, -2), (s, 0, -6)]), 0.4)


@recipe("pry_bar", "Engineering", "Pry bar", "Metal scrape / drag (workshop) x1.5.", 3, -19)
def _(v):
    x = [L("68-workshop", "workshop - scrape1"), L("68-workshop", "workshop - dragging metal"), L("68-workshop", "workshop - scrape3")][v]
    return CUT(foley(x, 1.5), 1.2, 0.3)


@recipe("sandbag_place", "Engineering", "Sandbag drop", "Heavy sack thump + sand shuffle.", 3, -19)
def _(v):
    return D.mix([(foley(L("50-rpg", "dropLeather"), 1.3 * jit()), 0, 0), (foley(L("rpg-sound-pack", "cloth-heavy"), 1.4), 0.02, -4),
                  (foley(L("fantozzi", ["Fantozzi-SandL1", "Fantozzi-SandR2", "Fantozzi-SandL3"][v]), 1.5), 0.05, -4)])


@recipe("gabion_place", "Engineering", "Gabion wall: place", "Wire mesh clatter + gravel pour.", 2, -19)
def _(v):
    return D.mix([(foley(L("68-workshop", ["workshop - metal clatter", "workshop - tool clatter"][v]), 1.5), 0, 0),
                  (steps(GRAV, 6, 0.07, 1.8), 0.1, -4)])


@recipe("gabion_done", "Engineering", "Gabion wall: complete", "Final clank + settling gravel + a satisfied tap.", 1, -18)
def _(v):
    return D.mix([(foley(L("68-workshop", "workshop - metal drop"), 1.4), 0, 0), (steps(GRAV, 4, 0.09, 1.8), 0.1, -6),
                  (foley(ev("100-cc0-metal", "hammer_01", 0), 1.6), 0.5, -3)])


@recipe("car_dismantle", "Engineering", "Car dismantling", "Ratchet + metal drops + short drill.", 3, -19)
def _(v):
    r = foley(L("68-workshop", ["workshop - ratchet1", "workshop - ratchet2", "workshop - ratchet1"][v]), 1.5)
    d = CUT(foley(L("68-workshop", ["workshop - drill short 1", "workshop - drill short 2", "workshop - drill1"][v]), 1.5), 0.8)
    m = foley(L("68-workshop", ["workshop - metal drop 2", "workshop - metal drop 3", "workshop - metal drop"][v]), 1.4)
    return D.mix([(r, 0, 0), (d, 0.6, -3), (m, 1.3, -2)])


@recipe("fuel_siphon", "Engineering", "Fuel siphon (loop)", "Trickling liquid + glugging bubbles x1.3.", 1, -24, "int")
def _(v):
    a = amb(D.stretch_loop(L("40-cc0-water", "loop_water_02"), 5.0 * 1.3), 1.3, 200)
    b = amb(D.stretch_loop(L("40-cc0-water", "loop_bubbles_02"), 5.0 * 1.3), 1.3, 200)
    return D.loopify(D.mix([(a, 0, -2), (b, 0, -6)], 5.0), 0.5)


@recipe("jerrycan_slosh", "Engineering", "Jerrycan slosh", "Bottle shake recordings x1.2 - a little fuel can.", 3, -20)
def _(v):
    return foley(L("liquid-bottle", f"bottle-shake-0{[2, 5, 8][v]}"), 1.2, 150)


# STRUCTURES ----------------------------------------------------------------------------------
@recipe("tower_climb", "Structures", "Tower climb", "Ladder creaks + wood steps x1.6.", 2, -20)
def _(v):
    parts = []
    for i in range(5):
        parts.append((CUT(foley(ev("different-steps", ["wood01", "wood02", "wood03"][i % 3], i), 1.6, 250), 0.25), i * 0.3, -2))
        if i % 2 == v: parts.append((CUT(foley(L("100-cc0-metal", ["wood_squeak_01", "wood_squeak_02"][i % 2]), 1.5, 250), 0.5), i * 0.3 + 0.05, -6))
    return D.mix(parts)


@recipe("tower_creak", "Structures", "Tower creaking under attack", "Tree creak + wood squeak x1.4 - strained timber.", 3, -20)
def _(v):
    x = [L("tree-creaking", ""), L("100-cc0-metal", "wood_squeak_02"), L("100-cc0-metal", "wood_cracking_03")][v]
    return CUT(foley(x, 1.4, 120, 0.09), 2.0, 0.4)


@recipe("tower_collapse", "Structures", "Tower collapse", "Breaking + cracking + falling timbers x1.4, low layer -6 dB.", 2, -13)
def _(v):
    b = D.autotrim(L("100-cc0-metal", ["wood_breaking_01", "wood_breaking_02"][v]))
    parts = [(foley(b, 1.4, 100, 0.1), 0, 0), (D.fadeout(LOW(b, 120, -6)[:int(1.5 * SR)].copy(), 0.6), 0, 0)]
    for i, n in enumerate(["wood_falling_01", "wood_falling_03", "wood_falling_05", "wood_falling_06"]):
        parts.append((foley(L("100-cc0-metal", n), 1.5), 0.25 + i * 0.22, -4 - i))
    parts.append((foley(L("35-wooden", "crack05"), 1.5), 0.05, -3))
    return D.mix(parts)


GEN = ("generator-loop", "loop_generator_1")


def gen_run(dur, k=1.35):
    x = L(*GEN)
    y = HP(T(x, k), 120)
    return D.stretch_loop(y, dur)


@recipe("gen_start", "Structures", "Generator start", "Engine crank (car engine start) x1.4 into the generator loop.", 2, -17)
def _(v):
    c = foley(L("car-engine-start", ""), 1.4, 120)
    return D.mix([(c, 0, 0), (D.fadeout(D.fadein(gen_run(2.0), 0.3), 0.8), len(c) / SR - 0.3, -2)])


@recipe("gen_run", "Structures", "Generator run (loop)", "Small petrol generator x1.35 - buzzy little engine.", 1, -22, "int")
def _(v): return D.loopify(gen_run(6.0), 0.3)


@recipe("gen_stop", "Structures", "Generator stop", "Run + machine shutting down x1.35.", 1, -18)
def _(v):
    return D.mix([(D.fadeout(gen_run(1.0), 0.6), 0, 0), (foley(L("machine-shutting-down", ""), 1.35, 120), 0.2, -2)])


@recipe("gen_out_of_fuel", "Structures", "Generator out of fuel", "Engine coughs and sputters (gated run), then dies.", 2, -18)
def _(v):
    y = gen_run(2.4)
    t = np.arange(len(y)) / SR
    gate = np.ones(len(y))
    for c in ([0.6, 1.1, 1.4, 1.75, 2.0] if v == 0 else [0.5, 0.8, 1.3, 1.6, 2.1]):
        gate *= 1 - 0.95 * np.exp(-((t - c) / 0.07) ** 2)
    y = D.fadeout(y * gate[:, None] * np.linspace(1, 0.5, len(y))[:, None], 0.4)
    return D.mix([(y.astype(np.float32), 0, 0), (foley(L("machine-shutting-down", ""), 1.5, 120), 2.1, -6)])


@recipe("floodlight_hum", "Structures", "Floodlight hum (loop)", "Electric buzz looped, x1.1, with a faint 50 Hz-ish body.", 1, -30, "int")
def _(v):
    x = D.stretch_loop(L("electric-buzz", ""), 4.0)
    return D.loopify(HP(T(x, 1.1), 90), 0.3)


# ENVIRONMENT ---------------------------------------------------------------------------------
@recipe("amb_day", "Environment", "Day city (loop)", "Wind x1.2 + birds x1.4 - a quiet street. (R16: the distant scream and the car alarm were removed: no civilian events.)", 1, -26, "int")
def _(v):
    D.seed(77)
    dur = 20.0
    w = D.stretch_loop(amb(L("wind", "Wind."), 1.2, 150), dur)
    b = amb(L("park-ambiences", "park_ambience_birds", 60, dur * 1.4 + 1), 1.4, 400)[:int(dur * SR)]
    return D.loopify(D.mix([(w, 0, -2), (b, 0, -6)], dur), 1.0)

@recipe("amb_night", "Environment", "Night (loop)", "Crickets x1.3 + low wind + distant tiny howl and groan.", 1, -27, "int")
def _(v):
    D.seed(78)
    dur = 20.0
    c = D.stretch_loop(amb(L("crickets-ambient", ""), 1.3, 800), dur)
    c2 = D.stretch_loop(amb(L("birdcricket", "cricket2"), 1.2, 800), dur)
    w = LPm(D.stretch_loop(amb(L("wind", "Wind2"), 1.1, 100), dur), 1500)
    howl = LPm(zvoice(L("wolf-monster", ""), 1.3), 2500)
    groan = LPm(zvoice(L("zombies-sound-pack", ZOMB[22]), 1.3), 2000)
    return D.loopify(D.mix([(c, 0, -2), (c2, 0, -10), (w, 0, -6), (ROOM(howl, 0.2, 0.4), 5.0, -16), (ROOM(groan, 0.2, 0.4), 14.0, -16)], dur), 1.0)


@recipe("car_alarm", "Environment", "Miniature car alarm", "Car signal / siren x1.5 - a toy-sized alarm.", 2, -20)
def _(v):
    x = L("car-signal", "") if v == 0 else L("sirens-and-alarm", "", 2, 3)
    return D.fadeout(foley(D.stretch_loop(x, 2.5) if v == 0 else x, 1.5, 400), 0.3)


@recipe("distant_scream", "Environment", "Distant tiny scream", "Screams pitched x1.42, lowpassed, roomy - far off in the city.", 3, -24)
def _(v):
    x = [L("female-scream-1", ""), L("war-on-water", "scream1"), L("war-on-water", "scream3")][v]
    return ROOM(LPm(voice(x), 3000), 0.15, 0.45)


@recipe("gas_hiss", "Environment", "Toxic gas hiss (loop)", "Steam hiss x1.3, filtered.", 1, -26, "int")
def _(v):
    x = np.concatenate([D.autotrim(L("steam-release", f"steam hisses - Marker #{i}.")) for i in (1, 2, 4)])
    return D.loopify(D.stretch_loop(amb(x, 1.3, 400), 5.0), 0.5)


@recipe("gas_bubble", "Environment", "Toxic bubbling (loop)", "Gastric bubbling + bubble loop x1.3 - rot gas from corpses.", 1, -26, "int")
def _(v):
    a = amb(L("gastric-distress", "", 0, 8), 1.3, 150)
    b = amb(D.stretch_loop(L("40-cc0-water", "loop_bubbles_1"), 6.5), 1.3, 150)
    return D.loopify(D.mix([(a, 0, 0), (b, 0, -6)], 5.0), 0.5)


@recipe("siren_loop", "Environment", "Police / ambulance siren (loop)", "R16: siren wail (aquinn, CC0) x1.3, small and tinny, looped for 3D siren voices.", 2, -20, "int")
def _(v):
    x = L("sirens-and-alarm", "", 1.0 + 2.0 * v, 5.0)
    return D.loopify(ROOM(HP(T(x, 1.3), 350), 0.06, 0.12), 0.5)


# UI (tactile miniature: model-kit switches, little latches) -----------------------------------
# Click transient tape x1.2-1.5 + a little low body (thwack lowpassed 150 Hz) so they never sound thin; dry, hard-cut.
KL = "202-more"   # owlishmedia "Key_Lock_Door_*" latch recordings


def body(g=-10, n=1, dur=0.1):
    x = D.autotrim(L("thwack", f"thwack-0{n}"))
    return D.fadeout(LOW(x, 150, g)[:int(dur * SR)].copy(), dur * 0.6)


def tk(x, k=1.3, cut=0.1, h=150):
    x = D.autotrim(x, -40, 0.001, 0.01)
    return CUT(HP(T(x, k), h), cut, 0.015)


def ui_mix(parts, cut=0.15):
    y = D.mix(parts)
    return D.cut(y, cut, 0.02) if MINI else y


@recipe("ui_tab", "UI", "Tab switch", "Model-kit toggle switch x1.3 + small body.", 3, -19)
def _(v): return ui_mix([(tk(L("51-ui", f"switch{[1, 7, 13][v]}.")), 0, 0), (body(-12, v + 1), 0, 0)], 0.09)


@recipe("ui_hover", "UI", "Card hover tick", "Tiny dry tick x1.4.", 3, -28)
def _(v): return ui_mix([(tk(L("interface-sounds", f"tick_00{[1, 2, 4][v]}"), 1.4, 0.05), 0, 0)], 0.05)


@recipe("ui_select", "UI", "Card select", "Small metal latch x1.4 + body.", 3, -19)
def _(v): return ui_mix([(tk(L(KL, f"Key_Lock_Door_{[3, 10, 17][v]:02d}"), 1.4, 0.12), 0, 0), (body(-10, v + 2), 0, 0)], 0.12)


@recipe("ui_purchase", "UI", "Purchase confirm", "Crisp latch ka-chunk with body, then a small cash tick (coin).", 3, -17)
def _(v):
    a = tk(L(KL, f"Key_Lock_Door_{[5, 21, 33][v]:02d}"), 1.3, 0.12)
    b = tk(L("50-rpg", "metalLatch"), 1.4, 0.08)
    c = tk(L("rpg-sound-pack", ["coin.", "coin2", "coin3"][v]), 1.5, 0.12, 400)
    return ui_mix([(a, 0, 0), (b, 0.035, -4), (body(-6, 3, 0.12), 0, 0), (c, 0.085, -5)], 0.24)


@recipe("ui_refused", "UI", "Refused / not enough money", "Short muted double buzz (error buzz lowpassed) + dull thunk.", 2, -19)
def _(v):
    e = tk(L("interface-sounds", f"error_00{[4, 6][v]}"), 1.1, 0.06)
    e = LPm(e, 1800)
    return ui_mix([(e, 0, 0), (e, 0.085, -2), (body(-8, 4, 0.08), 0, 0)], 0.17)


@recipe("ui_place_valid", "UI", "Placement valid", "Light toggle snick + tiny clink.", 2, -21)
def _(v): return ui_mix([(tk(L("interface-sounds", f"toggle_00{v + 1}"), 1.2, 0.08), 0, 0), (tk(L("68-workshop", "workshop - clink1"), 1.5, 0.06, 400), 0.01, -10)], 0.09)


@recipe("ui_place_invalid", "UI", "Placement invalid", "Dull low buzz + muffled clunk.", 2, -21)
def _(v):
    return ui_mix([(LPm(tk(L("interface-sounds", f"error_00{[1, 3][v]}"), 1.0, 0.1), 1500), 0, 0),
                   (tk(L("68-workshop", "workshop - clink thud"), 1.3, 0.1), 0, -4), (body(-8, 5), 0, 0)], 0.12)


@recipe("ui_place_confirm", "UI", "Place confirm", "Wooden thud with real low body + latch tick.", 3, -16)
def _(v):
    return ui_mix([(tk(L("thwack", f"thwack-0{v + 6}"), 1.3, 0.14), 0, 0), (body(-4, v + 6, 0.14), 0, 0),
                   (tk(L("100-cc0-metal", "metal_close_01"), 1.5, 0.08, 300), 0.005, -8)], 0.15)


@recipe("ui_rotate", "UI", "Rotate tick", "Ratchet tooth x1.4.", 3, -22)
def _(v): return ui_mix([(tk(ev("68-workshop", "workshop - ratchet1", v), 1.4, 0.06), 0, 0)], 0.07)


SQUAD = dict(rifle=("50-rpg", "metalClick", "select_001", 1.3), mg=(KL, "Key_Lock_Door_20", "select_002", 1.0),
             sniper=("51-ui", "switch27", "glass_001", 1.5), engineer=("100-cc0-metal", "keys_03", "pluck_001", 1.2),
             flame=("100-cc0-metal", "lock_open_01", "pluck_002", 1.0))


def squad_chirp(cls, v):
    pk, latch, blip, k = SQUAD[cls]
    a = tk(L(pk, latch), 1.4 + 0.1 * v, 0.1)
    b = tk(L("interface-sounds", blip), k * (1 + 0.06 * v), 0.1, 300)
    return ui_mix([(a, 0, 0), (b, 0.03, -5), (body(-10, 2), 0, 0)], 0.14)


for _cls, _name in [("rifle", "Rifle squad"), ("mg", "MG squad"), ("sniper", "Sniper"), ("engineer", "Engineers"), ("flame", "Flamethrowers")]:
    recipe(f"ui_squad_{_cls}", "UI", f"Squad select: {_name}", "Per-class chirp: its own latch/click + a tiny pitched blip.", 2, -19)(
        (lambda c: lambda v: squad_chirp(c, v))(_cls))


@recipe("ui_order_move", "UI", "Order: move", "Quick switch double-tick.", 2, -19)
def _(v):
    a = tk(L("51-ui", f"switch{[3, 9][v]}."), 1.3, 0.05)
    return ui_mix([(a, 0, 0), (a, 0.055, -3), (body(-12, 1), 0, 0)], 0.12)


@recipe("ui_order_attack", "UI", "Order: attack", "Sharp metal latch snap + body.", 2, -18)
def _(v): return ui_mix([(tk(L(KL, f"Key_Lock_Door_{[27, 39][v]:02d}"), 1.45, 0.12), 0, 0), (body(-7, 3), 0, 0)], 0.13)


@recipe("ui_order_garrison", "UI", "Order: garrison", "Little door latch closing + clink.", 2, -19)
def _(v):
    return ui_mix([(tk(L(KL, f"Key_Lock_Door_{[12, 44][v]:02d}"), 1.3, 0.12), 0, 0), (tk(L("68-workshop", "workshop - clink2"), 1.5, 0.06, 400), 0.06, -8),
                   (body(-8, 4), 0, 0)], 0.14)


@recipe("ui_pause_open", "UI", "Pause open", "Panel switch up + body.", 1, -19)
def _(v): return ui_mix([(tk(L("interface-sounds", "maximize_001"), 1.2, 0.14), 0, 0), (tk(L("51-ui", "switch19."), 1.3, 0.05), 0, -4), (body(-8, 2, 0.12), 0, 0)], 0.15)


@recipe("ui_pause_close", "UI", "Pause close", "Panel switch down + body.", 1, -19)
def _(v): return ui_mix([(tk(L("interface-sounds", "minimize_001"), 1.2, 0.14), 0, 0), (tk(L("51-ui", "switch22."), 1.2, 0.05), 0, -4), (body(-8, 5, 0.12), 0, 0)], 0.15)


@recipe("alert_attack", "UI", "Alert: under attack", "R16: soft rising two-note pluck (Kenney interface), short and pleasant.", 1, -20)
def _(v):
    a = D.autotrim(L("interface-sounds", "pluck_001")); b = D.autotrim(L("interface-sounds", "pluck_002"))
    return ui_mix([(a, 0, 0), (b, 0.11, 0), (body(-12, 2), 0, 0)], 0.45)

@recipe("alert_breach", "UI", "Alert: breach", "R16: soft falling two-note pluck (replaces the glitch double warning).", 1, -20)
def _(v):
    a = D.autotrim(L("interface-sounds", "pluck_002")); b = D.autotrim(L("interface-sounds", "pluck_001"))
    return ui_mix([(a, 0, 0), (b, 0.13, 0), (body(-12, 4), 0.13, 0)], 0.5)

@recipe("alert_ammo", "UI", "Alert: out of ammo", "Question blip + tiny dry-fire click.", 1, -18)
def _(v): return ui_mix([(tk(L("interface-sounds", "question_002"), 1.1, 0.25), 0, 0), (tk(L("war-on-water", "gunempty"), 1.5, 0.08), 0.22, -2), (body(-10, 1), 0.22, 0)], 0.4)


@recipe("alert_casualty", "UI", "Alert: casualty", "Low bong with weight.", 1, -18)
def _(v): return ui_mix([(D.autotrim(L("interface-sounds", "bong_001")), 0, 0), (body(-6, 7, 0.2), 0, 0)], 0.6)


@recipe("ui_upgrade_done", "UI", "Upgrade complete", "Ratchet zip + latch + coin ping.", 2, -17)
def _(v):
    r = tk(L("68-workshop", f"workshop - ratchet{v + 1}"), 1.6, 0.18)
    return ui_mix([(r, 0, -3), (tk(L(KL, "Key_Lock_Door_05"), 1.4, 0.1), 0.17, 0), (body(-6, 3), 0.17, 0),
                   (tk(L("interface-sounds", f"confirmation_00{v + 3}"), 1.2, 0.3), 0.24, -4)], 0.6)


@recipe("sting_daynight", "UI", "Day / night sting", "Short percussive jingle (Kenney jingles), dry, with body.", 2, -16)
def _(v): return ui_mix([(D.autotrim(L("85-short-music", ["jingles_HIT00", "jingles_HIT05"][v])), 0, 0), (body(-8, 7, 0.15), 0, 0)], 0.8)


@recipe("sting_gameover", "UI", "Game over sting", "Descending steel-drum jingle (Kenney jingles STEEL07) slowed x0.9 (heavier), low body, short room.", 1, -15)
def _(v):
    x = D.autotrim(L("85-short-music", "jingles_STEEL07"))
    x = D.tape(x, 0.9)
    return D.room(ui_mix([(x, 0, 0), (body(-6, 7, 0.25), 0, 0)], 1.6), 0.12, 0.2)


@recipe("power_click", "Structures", "Power relay click", "R19 #8: the only sound when lights / generators switch: a soft miniature relay click (Kenney switch, x1.15 on / x0.95 off, lowpassed 3 kHz, tiny body), quiet.", 2, -26)
def _(v):
    x = D.autotrim(L("51-ui", ["switch11.", "switch28."][v]))
    y = D.lp(D.hp(D.tape(x, [1.15, 0.95][v]), 180), 3000, 2)
    return D.room(D.mix([(y, 0, 0), (body(-16, 3, 0.06), 0, 0)]), 0.05, 0.12)


# VEHICLES (GAME_DESIGN 14f Humvee) -----------------------------------------------------------
CAR = "car-sound-effects-pack"   # ggbotnet, CC0


def veh_engine(dur):
    x = L(CAR, "Car_Engine_Loop_2")
    y = HP(T(x, 1.2), 70)            # big diesel: gentler than the generator (x1.35); the game raises the pitch with speed
    return D.mix([(D.stretch_loop(y, dur), 0, 0), (D.stretch_loop(LOW(x, 160, -8), dur), 0, 0)])


@recipe("veh_engine", "Vehicles", "Humvee engine (loop)", "Car engine loop x1.2 with a low layer; pitched by speed in game (idle .. fast).", 1, -20, "int")
def _(v): return D.loopify(veh_engine(5.0), 0.4)


@recipe("veh_engine_start", "Vehicles", "Humvee engine start", "Car engine start-up x1.25 into the engine loop.", 1, -17)
def _(v):
    c = foley(L(CAR, "Car_Engine_Start_Up"), 1.25, 90)
    return D.mix([(c, 0, 0), (D.fadeout(D.fadein(veh_engine(1.6), 0.25), 0.9), len(c) / SR - 0.35, -3)])


@recipe("veh_engine_stop", "Vehicles", "Humvee engine stop", "Car engine turning off x1.25.", 1, -18)
def _(v): return foley(L(CAR, "Car_Engine_Turning_Off"), 1.25, 90)


@recipe("veh_door_open", "Vehicles", "Humvee door open", "Car door open (latch + swing) x1.5, tiny room.", 2, -18)
def _(v): return foley(L(CAR, "Car_Door_Open"), 1.5 if v == 0 else 1.62, 150)


@recipe("veh_door_close", "Vehicles", "Humvee door close", "Car door slam x1.5 (heavy, metallic), tiny room.", 2, -16)
def _(v): return foley(L(CAR, "Car_Door_Close"), 1.45 if v == 0 else 1.58, 120)


# R20 (gun Humvee, runners, bombardment) ------------------------------------------------------
# All from OpenGameArt CC0 recordings. The bomb whistle is the one sound whose pitch contour is imposed by processing:
# a recorded steam whistle (bart, CC0) played back with a falling speed curve (varispeed), see bomb_whistle.
def rms(x): return float(np.sqrt((x.astype(np.float64) ** 2).mean() + 1e-12))


def varispeed(x, r0, r1, dur, curve=1.6):
    """Play x back with a playback-rate curve r0 -> r1 over `dur` seconds of output (tape speed ramp: pitch follows)."""
    n = int(dur * SR)
    t = np.linspace(0, 1, n)
    r = r1 + (r0 - r1) * (1 - t) ** curve
    pos = np.cumsum(r)
    pos = np.clip(pos, 0, len(x) - 2)
    i = pos.astype(np.int64); f = (pos - i)[:, None].astype(np.float32)
    return (x[i] * (1 - f) + x[i + 1] * f).astype(np.float32)


HMG = [("B_24P", 0), ("E_25P", 0), ("W_29P", 0), ("M_21P", 0)]   # .30-06 Springfield 1917 / Arisaka / Tikka, Mosin 7.62x54R (near mic)
NAVAL = "tiny-naval-battle"   # qubodup, CC0 (US military public-domain recordings)


@recipe("turret_mg", "Weapons", "Turret heavy MG round", "One round of the gun Humvee's M2-style heavy MG: full-power rifle shots (.30-06 / 7.62x54R) at tape x1.38 (heavier than the squad MG x1.5 and the rifle x1.7), chest boost, naval-gun thump (-7 dB re the shot, lowpassed) + low layer at original pitch (-9 dB re the shot), tail cut to 0.3 s so rounds at ~500 rpm stay distinct.", 4, -12)
def _(v):
    f, e = HMG[v]
    x = D.autotrim(ev(FA, f, e))
    y = T(x, 1.38 * jit(0.03)); y = HP(y, 90); y = EQ(y, 230, 3, 0.9); y = EQ(y, 2800, 2, 0.8); y = CUT(y, 0.3, 0.12)
    y = ROOM(y, 0.08, 0.2)
    th = CUT(LPm(T(D.autotrim(L(NAVAL, "GunShot.")), 1.3), 220), 0.22, 0.12)
    th = th * (rms(y) / max(rms(th), 1e-6))                            # thump level relative to the shot, not absolute
    lo = D.fadeout(D.hp(LOW(x, 140, 0), 35)[:int(0.32 * SR)].copy(), 0.15)
    lo = lo * (rms(y) / max(rms(lo), 1e-6)) if MINI else lo
    return D.mix([(y, 0, 0), (th, 0, -7), (lo, 0, -9)])


@recipe("runner_shriek", "Zombies", "Runner shriek", "R20 runner spotting a target: human evil screeches (nocturnalvanguard) / a ghoul shriek (darsycho), rubberband pitch x1.38 (shriller than the walker's x1.3 aggro), cut to ~0.85 s.", 5, -15)
def _(v):
    x = ev("evil-screech", "evil_screech_1", v) if v < 4 else ev("hungry-ghoul", "hungry-ghoul", 8)
    y = zvoice(x, 1.38)
    y = EQ(y, 3200, 2, 0.8)
    return CUT(y, 0.85, 0.25)


@recipe("runner_step", "Zombies", "Runner bare-foot slap", "One sprinting bare-foot footfall: wet squish impact slap (8 wet squish impacts, CC0) + stone heel step (Fantozzi, CC0), tape x1.7, hp 200, tiny room. (Re-sourced for the release: the earlier wet-towel pack ships an MIT/zlib licence file, not CC0.)", 6, -22)
def _(v):
    slap = CUT(D.autotrim(L("8-wet-squish", f"impactsplat0{[1, 2, 3, 5, 6, 8][v]}")), 0.1, 0.05)
    heel = CUT(D.autotrim(ev("fantozzi", ["Fantozzi-StoneL1", "Fantozzi-StoneR1", "Fantozzi-StoneL2", "Fantozzi-StoneR2", "Fantozzi-StoneL3", "Fantozzi-StoneR3"][v], 0)), 0.12, 0.05)
    return CUT(foley(D.mix([(slap, 0, 0), (heel, 0.004, -5)]), 1.7 * jit(0.05), 200, 0.04, 0.1), 0.16, 0.05)


def jet_roar(dur, v):
    roar = D.stretch_loop(L("rocket-launch", "launch", 1.9, 3.6), dur)                  # qubodup rocket launch: sustained roar
    whine = D.stretch_loop(HP(T(L("thruster", "space_ship", 1.0 + v, 4.0), 1.2), 400), dur)   # ezduzziteh thruster: turbine hiss
    body = L("underwater-or-space-engine", "underwater_or_space_engine", 10 + 20 * v, dur)    # gmason engine rumble
    return roar, whine, body


@recipe("bomber_flyover", "Abilities", "Bomber flyover", "R20 flying-wing jet pass, 16 s: rocket-launch roar x1.15 (qubodup) + thruster whine x1.2 (ezduzziteh) + engine rumble (gmason) + low layer -6 dB at original pitch. Steady core with 2.5 s fade-in / 4 s fade-out: the engine moves the voice along the run (distance falloff, pan, lowpass) and applies the doppler shift.", 2, -14)
def _(v):
    dur = 16.0
    roar, whine, body = jet_roar(dur, v)
    r = LPm(HP(T(roar, 1.15), 60), 7000)[:int(dur * SR)]
    w = whine[:int(dur * SR)]
    b = HP(T(body, 1.1), 40)[:int(dur * SR)]
    lo = LOW(D.mix([(roar, 0, 0), (body, 0, 0)]), 120, -6)[:int(dur * SR)]
    y = D.mix([(r, 0, 0), (w, 0, -9), (b, 0, -5), (lo, 0, 0)], dur)
    return D.fadein(D.fadeout(y, 4.0), 2.5)


@recipe("bomb_whistle", "Abilities", "Falling bomb whistle", "R20 falling bomb, 1.6 s: a recorded steam whistle (bart, CC0) played back with a falling speed curve (varispeed x2.1 -> x1.15: the pitch drops about an octave as the bomb falls), air rush from a whoosh (pyranostudios) high-passed, swelling in as it nears. The glide is imposed by processing; the tone itself is the recording.", 3, -18)
def _(v):
    x = D.stretch_loop(L("steam-whistle", "steam_whistle.", 0.25, 1.8), 5.0)
    r0, r1 = [(2.1, 1.15), (2.0, 1.05), (2.25, 1.2)][v]
    dur = 1.6
    w = varispeed(x, r0, r1, dur) if MINI else x[:int(dur * SR)]
    w = D.lp(w, 6000)
    air = HP(D.stretch_loop(L("air-whoosh", "whoosh2", 0.0, 5.0), dur), 900)[:int(dur * SR)]
    y = D.mix([(w, 0, 0), (air, 0, -10)], dur)
    env = (np.linspace(0, 1, len(y)) ** 1.8 * 0.9 + 0.1)[:, None]
    return D.fadeout(D.fadein((y * env).astype(np.float32), 0.15), 0.04)


@recipe("bomb_blast", "Explosions", "HE bomb blast", "R20 HE bomb: bigger than the car blast - crack + body at tape x1.3 (car x1.45), ship-hit body (thimras), muffled-explosion sub thump and a low layer at original pitch -4 dB (car -12, chain -3), 2.4 s tail, debris rain.", 3, -8)
def _(v):
    crack = [("explosion-0", "explosion"), ("war-on-water", "boatexplode"), ("explosions-4", "explosion2")][v]
    body = [("battle-at-sea", "cannon_hit_ship_short"), ("battle-at-sea", "ship_destroyed_short"), ("battle-at-sea", "cannon_hit_1")][v]
    a = boom(L(*crack), 1.3, -4, 2.4)
    b = boom(L(*body), 1.2, -6, 2.6)
    sub = LOW(D.autotrim(L("muffled-distant", "")), 90, -2)[:int(3 * SR)]
    return D.mix([(a, 0, 0), (b, 0.01, -2), (D.fadeout(sub.copy(), 1.2), 0, 0), (debris(2.2, 18), 0.25, -4)])


@recipe("incendiary_whoosh", "Explosions", "Incendiary bomb", "R20 incendiary impact: fireball whoosh (julien-matthey via diligentcircle) x1.2 + flare ignition + swish + a small pop (car-blast crack, low -12 dB) + the first second of fire roar.", 3, -11)
def _(v):
    fb = foley(L("fireball-1", ""), 1.2 * jit(), 80)
    fl = foley(L("flare-ignition", ""), 1.1, 120)
    sw = foley(L("swishes", f"swish-{[4, 8, 12][v]}."), 0.9 if MINI else 1.0, 80)
    pop = boom(L(*[("explosions-4", "explosions4"), ("explosion-0", "explosion"), ("explosions-4", "explosion2")][v]), 1.5, -12, 0.8)
    return D.mix([(fb, 0, 0), (pop, 0, -6), (fl, 0.03, -4), (sw, 0, -5), (D.fadeout(fire(2.0, 1.2, 12 + 3 * v), 1.4), 0.15, -3)])


@recipe("fire_pool", "Abilities", "Incendiary fire pool (loop)", "R20 burning pool (3.4 m): fireplace fire x1.15 + crackling x1.25 + a low roar (rocket-launch roar lowpassed 500 Hz) - bigger and deeper than the flamer's burning_puddle.", 1, -20, "int")
def _(v):
    dur = 8.0
    a = HP(fire(dur, 1.15, 4), 120)
    b = D.stretch_loop(amb(L("fire-crackling", ""), 1.25, 300), dur)
    r = D.lp(D.hp(D.stretch_loop(L("rocket-launch", "launch", 2.2, 3.2), dur), 60), 500, 2)
    r = r * (rms(a) / max(rms(r), 1e-6))
    return D.loopify(D.mix([(a, 0, 0), (b, 0, -6), (r, 0, -9)], dur), 0.6)


# GIANTS (irradiated giant zombies, docs/GIANTS_APPROVED.md) ----------------------------------
# All from OpenGameArt CC0 recordings. Doctrine for things this big in the miniature world: the giants are NOT
# miniaturised like the small zombies (x1.3 up). Their bodies are slowed / pitched DOWN (tape x0.65-0.95, rubberband
# x0.6-0.92) and every weight-bearing sound keeps a controlled low layer at the ORIGINAL pitch (LOW, like bomb_blast /
# car_explosion): Hulk -8 dB, Behemoth -5 dB, Colossus -2 dB. Detail layers (gravel, debris, crackle) stay tabletop-small
# (tape x1.5-1.8) so the scale reads: a huge thing in a tiny world. "Irradiated": a faint crackle / steam-hiss layer.
TROLL = "big-scary-troll"        # darsycho
BEAST = "monster-or-beast"       # pauliuw
HITS = "37-hits"                 # qubodup (independent.nu ljudbank)
BFH = "75-cc0-breaking"          # rubberduck


def crackle(dur, k=1.0, v=0):
    """Irradiated crackle / sizzle: steam hiss (bart) band-limited + fuse crackle (themightyglider), dur seconds."""
    h = D.stretch_loop(D.autotrim(L("steam-release", f"steam hisses - Marker #{1 + v % 5}")), dur)
    h = D.lp(D.hp(T(h, k), 1500), 7000)
    f = D.stretch_loop(D.autotrim(L("simple-fuse", "fuse_0")), dur)
    f = HP(T(f, 1.1 * k), 600)
    return D.mix([(h, 0, 0), (f, 0, -4)], dur)


def gravel_bits(n, dur, k=1.7, g=-8):
    """Tabletop-small grit / pebbles settling (gravel steps + rock falls), n bits over dur seconds."""
    parts = []
    srcs = [("different-steps", "gravel"), (BFH, "bfh1_rock_falling_02"), (BFH, "bfh1_rock_falling_04"), (BFH, "bfh1_rock_falling_08")]
    for i in range(n):
        p, s = srcs[i % len(srcs)]
        x = CUT(foley(ev(p, s, i), k * jit(0.12), 300), 0.2)
        t = (D.RNG.random() ** 1.4) * dur
        parts.append((D.pan(x, D.RNG.random() * 1.2 - 0.6), t, g - 8 * t / max(dur, 1e-3) - D.RNG.random() * 5))
    return D.mix(parts)


def thump(x, k, low, h=45, tail=0.6):
    """A heavy body impact: x at tape k (k < 1 = slower / deeper), hp h, short room, + LOW layer at original pitch."""
    x = D.autotrim(x)
    y = CUT(HP(T(x, k * jit(0.03)), h), tail, tail * 0.4)
    y = ROOM(y, 0.1, 0.16)
    lo = D.fadeout(LOW(x, 120, low)[:int(tail * 1.3 * SR)].copy(), tail * 0.6)
    return D.mix([(y, 0, 0), (lo, 0, 0)])


STOMPS = [(HITS, "hit02"), (HITS, "hit07"), (HITS, "hit08"), (HITS, "hit33"), (HITS, "hit21"), (HITS, "hit22")]


@recipe("giant_step_hulk", "Giants", "Hulk footfall", "Heavy bare-foot thud of a 5.25 m brute: mech stomp (hc) x0.95 + a low punch hit (qubodup) x0.9 + jump landing (qubodup), low layer at original pitch -8 dB, a pinch of tabletop gravel.", 4, -19)
def _(v):
    a = thump(L("mech-stomp", "stomp"), 0.95, -8, 50, 0.45)
    b = thump(L(*STOMPS[v]), 0.9, -10, 50, 0.4)
    c = foley(L("jump-landing", "jumpland."), 1.0, 60, 0.06, 0.1)
    return CUT(D.mix([(a, 0, 0), (b, 0.004, -3), (c, 0, -6), (gravel_bits(3, 0.25), 0.03, -4)]), 0.7, 0.25)


@recipe("giant_step_behemoth", "Giants", "Behemoth footfall", "A 10.5 m knuckle-walker's step: the knuckles land (mud slap, rubberduck + low punch, qubodup, x0.9) then the foot thump 90 ms later (mech stomp x0.85 + low punch x0.8), low layer at original pitch -5 dB, gravel settling.", 4, -17)
def _(v):
    kn = D.mix([(thump(L("25-cc0-mud", f"mud_{[3, 5, 13, 19][v]:02d}"), 0.9, -12, 60, 0.3), 0, 0),
                (thump(L(*STOMPS[(v + 2) % 6]), 0.9, -9, 50, 0.35), 0.002, -2)])
    ft = thump(L("mech-stomp", "stomp"), 0.85, -5, 40, 0.6)
    pb = thump(L(*STOMPS[(v + 3) % 6]), 0.8, -8, 40, 0.5)
    return CUT(D.mix([(kn, 0, -3), (ft, 0.09, 0), (pb, 0.094, -3), (gravel_bits(5, 0.45), 0.12, -3)]), 1.0, 0.35)


@recipe("giant_step_colossus", "Giants", "Colossus footfall", "A 21 m walking reactor's footfall: an earth-shaking boom - mech stomp x0.75 + low punch x0.72 + muffled distant explosion (nenadsimic) sub at original pitch, low layer -2 dB, a short ground shake (mieki256 earthquake) and a pebble / debris rattle (rubberduck, x1.7).", 4, -14)
def _(v):
    ft = thump(L("mech-stomp", "stomp"), 0.75, -2, 35, 0.8)
    pb = thump(L(*STOMPS[(v + 1) % 6]), 0.72, -4, 35, 0.7)
    sub = D.fadeout(LOW(D.autotrim(L("muffled-distant", "")), 90, -3)[:int(1.4 * SR)].copy(), 0.9)
    sh = D.fadeout(D.fadein(HP(L("earthquake", "shake", 0.3 + 0.9 * v, 1.6), 60), 0.05), 1.0)
    return CUT(D.mix([(ft, 0, 0), (pb, 0.006, -3), (sub, 0, 0), (sh, 0.04, -10), (gravel_bits(9, 0.9), 0.1, -2)]), 1.7, 0.6)


def roar_crackle(y, v, g=-20):
    return D.mix([(y, 0, 0), (D.fadein(crackle(len(y) / SR, 1.0, v), 0.3), 0.1, g)])


@recipe("giant_roar_hulk", "Giants", "Hulk roar", "Troll roars (darsycho) at rubberband pitch x0.92 + a zombie growl (zombies sound pack) x0.85 underneath, faint irradiated crackle (steam hiss + fuse), ~1.3 s. Deeper than any small zombie (those are x1.3 up).", 4, -15)
def _(v):
    r = D.autotrim(ev(TROLL, "troll-roars", v))
    r = HP(P(r, 0.92 * jit(0.03), 0.95), 60)
    z = HP(P(D.autotrim(L("zombies-sound-pack", ZOMB[[5, 8, 14, 22][v]])), 0.85, 0.95), 70)
    y = D.mix([(r, 0, 0), (CUT(z, len(r) / SR, 0.3), 0.05, -7)])
    return CUT(ROOM(roar_crackle(y, v, -22), 0.12, 0.16), 1.9, 0.5)


@recipe("giant_roar_behemoth", "Giants", "Behemoth roar", "Beast / demon growls (pauliuw) pitched down x0.78 (rubberband), a bear growl (antumdeluge, US FWS recording) x0.8 and a troll roar (darsycho) x0.72 layered, low layer at original pitch -6 dB, irradiated crackle, ~2.4 s.", 3, -14)
def _(v):
    src = L(BEAST, ["Beast Growl 2", "Beast Growl 3", "Demon Growl"][v])
    b = HP(P(D.autotrim(src), 0.78, 0.9), 45)
    br = HP(P(D.autotrim(ev("bear-growls", f"bear_0{1 + v % 2}", v)), 0.8, 0.9), 50)
    t = HP(P(D.autotrim(ev(TROLL, "troll-roars", v + 3)), 0.72, 0.85), 45)
    lo = LOW(D.autotrim(src), 160, -6)
    y = D.mix([(b, 0, 0), (CUT(br, 2.4, 0.5), 0.08, -5), (CUT(t, 2.4, 0.5), 0.0, -6), (lo, 0, 0)])
    return CUT(ROOM(roar_crackle(y, v + 1, -21), 0.15, 0.18), 2.6, 0.7)


@recipe("giant_roar_colossus", "Giants", "Colossus roar", "The deep monster roar (trazzz123) / t-rex calls (caveboytup, made from CC0 alligator / lion / elk) pitched down x0.68 (rubberband), a troll roar x0.6 and a bear growl x0.65 layered, low layer at original pitch -3 dB, the hiss-crackle of the open reactor core, ~3.4 s.", 3, -13)
def _(v):
    base = D.autotrim(L("cc0-deep-monster", "monster_roar")) if v == 0 else D.autotrim(ev("t-rex", "t-rex_calls", [2, 4][v - 1]))
    a = HP(P(base, 0.68, 0.85), 35)
    t = HP(P(D.autotrim(ev(TROLL, "troll-roars", v + 1)), 0.6, 0.8), 35)
    br = HP(P(D.autotrim(ev("bear-growls", f"bear_0{2 - v % 2}", v + 1)), 0.65, 0.85), 40)
    lo = LOW(base, 140, -3)
    y = D.mix([(CUT(a, 3.4, 0.8), 0, 0), (CUT(t, 3.0, 0.8), 0.1, -5), (CUT(br, 3.0, 0.8), 0.25, -8), (lo[:int(3.4 * SR)], 0, 0)])
    return CUT(ROOM(roar_crackle(y, v + 2, -19), 0.2, 0.2), 3.5, 0.9)


def slam_body(k, low, v):
    """Ground slam core: low punch hits + the dull explosion (qubodup) + mech stomp, slowed by k, LOW at original pitch."""
    a = thump(L(*STOMPS[v % 6]), k, low, 40, 0.7)
    b = thump(L("dull-explosion", "explosion_dull"), k * 0.9, low - 2, 40, 0.5)
    c = thump(L("mech-stomp", "stomp"), k * 0.85, low, 35, 0.8)
    return D.mix([(a, 0, 0), (b, 0.003, -2), (c, 0.006, -2)])


@recipe("giant_slam_hulk", "Giants", "Hulk slam", "The Hulk's double-fist ground slam: low punch hits + dull explosion (qubodup) + mech stomp at tape x0.9, low layer -6 dB at original pitch, rock breaking (rubberduck) x1.5 and tabletop pebbles.", 3, -13)
def _(v):
    y = slam_body(0.9, -6, v)
    rk = foley(L(BFH, f"bfh1_rock_breaking_0{v + 1}"), 1.5, 200)
    return CUT(D.mix([(y, 0, 0), (rk, 0.01, -8), (gravel_bits(8, 0.7), 0.05, -2)]), 1.3, 0.4)


@recipe("giant_slam_behemoth", "Giants", "Behemoth slam", "Both fists of a 10.5 m beast slam down: two slam cores 40 ms apart at tape x0.8, chunky explosion body (joth) x0.9, low layer -4 dB at original pitch, rock breaking + debris rain (x1.7) + pebbles.", 3, -12)
def _(v):
    y1 = slam_body(0.8, -4, v); y2 = slam_body(0.82, -5, v + 3)
    ch = thump(L("chunky-explosion", ""), 0.9, -6, 40, 1.0)
    rk = foley(L(BFH, f"bfh1_rock_breaking_0{(v + 1) % 3 + 1}"), 1.4, 200)
    return CUT(D.mix([(y1, 0, 0), (y2, 0.04, -1), (ch, 0.01, -5), (rk, 0.03, -7), (debris(1.4, 14), 0.12, -6),
                      (gravel_bits(10, 1.0), 0.06, -3)]), 2.0, 0.6)


@recipe("giant_slam_colossus", "Giants", "Colossus stomp", "The Colossus sumo stomp: slam core at tape x0.7, muffled explosion sub (original pitch), chunky explosion body x0.85, low layer -2 dB, earthquake shake tail (mieki256), debris rain + pebbles.", 3, -11)
def _(v):
    y = slam_body(0.7, -2, v)
    ch = thump(L("chunky-explosion", ""), 0.85, -4, 35, 1.4)
    sub = D.fadeout(LOW(D.autotrim(L("muffled-distant", "")), 90, -1)[:int(2.2 * SR)].copy(), 1.4)
    sh = D.fadeout(D.fadein(HP(L("earthquake", "shake", 0.2 + 1.0 * v, 2.6), 50), 0.08), 1.6)
    return CUT(D.mix([(y, 0, 0), (ch, 0.01, -3), (sub, 0, 0), (sh, 0.05, -8), (debris(2.2, 20), 0.15, -5),
                      (gravel_bits(14, 1.6), 0.08, -3)]), 3.0, 1.0)


@recipe("giant_sac_burst", "Giants", "Sac burst", "A uranium sac pops: wet impact splat (qubodup) + slime squelches (rubberduck / starninjas) at tape x1.1, a splash of ichor (rubberduck) x1.2, then a sizzling hiss (steam release, bart) + crackle (fuse, themightyglider) fading over ~1 s; small low layer -12 dB.", 4, -15)
def _(v):
    sp = foley(L("8-wet", f"impactsplat0{[1, 3, 5, 7][v]}"), 1.1, 80, 0.06, 0.12)
    sl = foley(L("40-cc0-water", f"slime_{[4, 9, 10, 13][v]:02d}"), 1.15, 120)
    sw = foley(L("10-slime", f"slime.{[3, 5, 7, 9][v]}."), 1.1, 150)
    spl = foley(L("40-cc0-water", f"splash_{[4, 9, 10, 2][v]:02d}"), 1.2, 150)
    hiss = D.fadeout(D.fadein(crackle(1.3, 1.0, v), 0.04), 0.9)
    lo = D.fadeout(LOW(D.autotrim(L("8-wet", f"impactsplat0{[1, 3, 5, 7][v]}")), 140, -12)[:int(0.4 * SR)].copy(), 0.25)
    return CUT(D.mix([(sp, 0, 0), (sl, 0.0, -3), (sw, 0.02, -5), (spl, 0.05, -6), (hiss, 0.08, -9), (lo, 0, 0)]), 1.5, 0.6)


@recipe("giant_drip", "Giants", "Sac drip", "A glowing drop lands and sizzles: a water drop (ceoxblackj) x1.3 + a tiny steam hiss / crackle puff (bart / themightyglider) x1.2, 0.4 s; very quiet in game.", 4, -27)
def _(v):
    d = CUT(D.autotrim(ev("water-drops", "water", [3, 6, 9, 12][v], thresh=-24)), 0.18, 0.06)
    d = HP(T(d, 1.3 * jit(0.08)), 300)
    h = D.fadeout(D.fadein(crackle(0.3, 1.2, v), 0.02), 0.22)
    return CUT(ROOM(D.mix([(d, 0, 0), (h, 0.03, -10)]), 0.05, 0.1), 0.4, 0.15)


@recipe("giant_hit", "Giants", "Round hits a giant", "A meaty thwack on giant flesh: punch hit (qubodup) x1.15 + wet splat (qubodup) x1.3, 0.3 s; quieter than the gun shot (impact_flesh is too small and wet for a 400-6000 hp body).", 4, -18)
def _(v):
    h = foley(L(HITS, ["hit12", "hit14", "hit17", "hit26"][v]), 1.15, 90, 0.05, 0.1)
    s = foley(L("8-wet", f"impactsplat0{[2, 4, 6, 8][v]}"), 1.3, 150)
    return CUT(D.mix([(h, 0, 0), (s, 0.005, -6)]), 0.3, 0.12)


@recipe("giant_fall_hulk", "Giants", "Hulk death fall", "A 5.25 m body lands on its face: the knees (low punch x0.9), then the torso (slam core x0.85: punch + dull explosion + mech stomp) with the low layer at original pitch -6 dB, tree-fall thud (kheetor) and settling pebbles.", 2, -13)
def _(v):
    kn = thump(L(*STOMPS[v]), 0.9, -8, 45, 0.4)
    bd = slam_body(0.85, -6, v + 2)
    tf = thump(L("tree-chop", "chop-tree-fall", 1.6, 1.0), 0.9, -10, 50, 0.8)
    return CUT(D.mix([(kn, 0, -4), (bd, 0.35, 0), (tf, 0.36, -7), (gravel_bits(10, 1.0), 0.4, -3)]), 1.9, 0.6)


@recipe("giant_fall_behemoth", "Giants", "Behemoth death fall", "A 10.5 m body buckles and rolls onto its side: front thump (slam core x0.85), then the big roll-over landing (slam core x0.75 + chunky explosion body x0.8), low layer -3 dB at original pitch, debris rain + pebbles.", 2, -12)
def _(v):
    a = slam_body(0.85, -6, v)
    b = slam_body(0.75, -3, v + 3)
    ch = thump(L("chunky-explosion", ""), 0.8, -5, 35, 1.2)
    return CUT(D.mix([(a, 0, -5), (b, 0.45, 0), (ch, 0.46, -4), (debris(1.8, 16), 0.55, -6), (gravel_bits(12, 1.4), 0.5, -3)]), 2.8, 0.8)


@recipe("giant_fall_colossus", "Giants", "Colossus death fall", "A 21 m body crashes face down: slam core x0.65, chunky explosion body x0.8, muffled explosion sub at original pitch, low layer -1 dB, earthquake rumble tail (mieki256), the heaviest debris rain; the biggest landing in the game.", 2, -10)
def _(v):
    b = slam_body(0.65, -1, v)
    ch = thump(L("chunky-explosion", ""), 0.8, -3, 30, 1.6)
    sub = D.fadeout(LOW(D.autotrim(L("muffled-distant", "")), 85, 0)[:int(2.8 * SR)].copy(), 1.8)
    sh = D.fadeout(D.fadein(HP(L("earthquake", "shake", 0.5 + 1.2 * v, 3.2), 45), 0.1), 2.0)
    return CUT(D.mix([(b, 0, 0), (ch, 0.01, -2), (sub, 0, 0), (sh, 0.05, -6), (debris(2.8, 26), 0.15, -4),
                      (gravel_bits(18, 2.2), 0.1, -2)]), 3.8, 1.2)


@recipe("giant_core_burst", "Giants", "Colossus core burst", "The Colossus' uranium core bursts: explosion crack x1.2 (tinyworlds / war-on-water) + ship-hit body (thimras) x1.1, a deep wet splash (rubberduck splash x0.8 + qubodup splat x0.85 + lo-fi squelch), muffled sub (+3 dB) + low layer at original pitch 0 dB (bigger than bomb_blast through the low end, not louder at peak), then a crackling radioactive hiss (steam release + fuse + fireplace crackle) fading over 2.5 s.", 2, -9)
def _(v):
    a = boom(L(*[("explosion-0", "explosion"), ("war-on-water", "shipexplode")][v]), 1.2, 0, 2.6)
    b = boom(L("battle-at-sea", ["ship_destroyed_short", "cannon_hit_ship_short"][v]), 1.1, -4, 2.6)
    wet = D.mix([(thump(L("40-cc0-water", "splash_04"), 0.8, -6, 60, 0.9), 0, 0), (foley(L("8-wet", "impactsplat05"), 0.85, 60), 0.02, -3),
                 (foley(L("lo-fi-squelch", "squelch noise."), 0.9, 80), 0.05, -9)])
    sub = D.fadeout(LOW(D.autotrim(L("muffled-distant", "")), 85, 0)[:int(3.2 * SR)].copy(), 2.0)
    hiss = D.fadeout(D.mix([(crackle(3.0, 1.0, v), 0, 0), (fire(3.0, 1.15, 6 + 3 * v), 0, -5)], 3.0), 2.2)
    return CUT(D.mix([(a, 0, 0), (b, 0.01, -3), (wet, 0.02, -4), (sub, 0, 3), (hiss, 0.25, -7), (debris(2.0, 16), 0.3, -8)]), 3.6, 1.0)


@recipe("giant_pool", "Giants", "Radiation pool (loop)", "A glowing radiation pool sizzling and bubbling: bubble loop (bmaczero) x0.9 band-limited 160 Hz-3 kHz + small bubbles (rubberduck) x1.1 + a soft steam hiss / crackle (bart / themightyglider) with a slow tremolo; quiet.", 1, -27, "int")
def _(v):
    dur = 6.0
    b = D.stretch_loop(HP(LPm(T(L("bubble-sound", "bubbles-loop1-amp"), 0.9), 3000), 160), dur)   # no rumble: a sizzle
    s = D.stretch_loop(amb(L("40-cc0-water", "loop_bubbles_02"), 1.1, 200), dur)
    h = D.tremolo(crackle(dur, 1.0, 2), 0.7, 0.4)
    return D.loopify(D.mix([(b, 0, 0), (s, 0, -6), (h, 0, -12)], dur), 0.5)
