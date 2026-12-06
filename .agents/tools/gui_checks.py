#!/usr/bin/env python3
"""Assert the colour, capacity and timing claims of docs/gui/frontend-plan.md.

Usage: python3 -I .agents/tools/gui_checks.py
Needs numpy. Exits non-zero (assertion) if any claim in the plan is false.
"""
import itertools
import numpy as np

# ---- palette (section 3.2) ---------------------------------------------------
INK, SLATE_D, SLATE_M, SLATE_L = "#2a3040", "#3e4e6e", "#5a6988", "#8b9bb4"
CREAM, TAN_D = "#e9d4d0", "#97695a"
GREEN, AMBER, RED, RED_FILL = "#84c669", "#fdbe53", "#c34b35", "#a63a2a"
LIVERY = {"A blue": "#4477AA", "B wine": "#882255", "C ivory": "#F4F1EA", "D lilac": "#B9A2E8"}


def lin(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def rgb(h):
    h = h.lstrip("#")
    return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], float) / 255


def lum(h):
    r, g, b = lin(rgb(h))
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(a, b):
    hi, lo = sorted((lum(a), lum(b)), reverse=True)
    return (hi + 0.05) / (lo + 0.05)


M = {
    "protan": np.array([[0.152286, 1.052583, -0.204868], [0.114503, 0.786281, 0.099216], [-0.003882, -0.048116, 1.051998]]),
    "deutan": np.array([[0.367322, 0.860646, -0.227968], [0.280085, 0.672501, 0.047413], [-0.011820, 0.042940, 0.968881]]),
    "tritan": np.array([[1.255528, -0.076749, -0.178779], [-0.078411, 0.930809, 0.147602], [0.004733, 0.691367, 0.303900]]),
}


def lab(h, kind):
    c = lin(rgb(h))
    if kind != "normal":
        c = np.clip(M[kind] @ c, 0, 1)
    m = np.array([[0.4124564, 0.3575761, 0.1804375], [0.2126729, 0.7151522, 0.0721750], [0.0193339, 0.1191920, 0.9503041]])
    xyz = m @ c / np.array([0.95047, 1.0, 1.08883])
    f = np.where(xyz > 216 / 24389, np.cbrt(xyz), (24389 / 27 * xyz + 16) / 116)
    return np.array([116 * f[1] - 16, 500 * (f[0] - f[1]), 200 * (f[1] - f[2])])


def de2000(l1, l2):
    L1, a1, b1 = l1; L2, a2, b2 = l2
    C1, C2 = np.hypot(a1, b1), np.hypot(a2, b2); Cb = (C1 + C2) / 2
    G = 0.5 * (1 - np.sqrt(Cb ** 7 / (Cb ** 7 + 25 ** 7)))
    a1p, a2p = (1 + G) * a1, (1 + G) * a2
    C1p, C2p = np.hypot(a1p, b1), np.hypot(a2p, b2)
    h1 = np.degrees(np.arctan2(b1, a1p)) % 360; h2 = np.degrees(np.arctan2(b2, a2p)) % 360
    dL, dC = L2 - L1, C2p - C1p
    dh = h2 - h1
    if C1p * C2p == 0: dh = 0
    elif dh > 180: dh -= 360
    elif dh < -180: dh += 360
    dH = 2 * np.sqrt(C1p * C2p) * np.sin(np.radians(dh / 2))
    Lb, Cbp = (L1 + L2) / 2, (C1p + C2p) / 2
    if C1p * C2p == 0: hb = h1 + h2
    elif abs(h1 - h2) <= 180: hb = (h1 + h2) / 2
    elif h1 + h2 < 360: hb = (h1 + h2 + 360) / 2
    else: hb = (h1 + h2 - 360) / 2
    T = (1 - 0.17 * np.cos(np.radians(hb - 30)) + 0.24 * np.cos(np.radians(2 * hb))
         + 0.32 * np.cos(np.radians(3 * hb + 6)) - 0.20 * np.cos(np.radians(4 * hb - 63)))
    dth = 30 * np.exp(-(((hb - 275) / 25) ** 2))
    Rc = 2 * np.sqrt(Cbp ** 7 / (Cbp ** 7 + 25 ** 7))
    Sl = 1 + 0.015 * (Lb - 50) ** 2 / np.sqrt(20 + (Lb - 50) ** 2)
    Sc, Sh = 1 + 0.045 * Cbp, 1 + 0.015 * Cbp * T
    Rt = -np.sin(np.radians(2 * dth)) * Rc
    return float(np.sqrt((dL / Sl) ** 2 + (dC / Sc) ** 2 + (dH / Sh) ** 2 + Rt * (dC / Sc) * (dH / Sh)))


def worst(a, b):
    return min(de2000(lab(a, k), lab(b, k)) for k in ("normal", "protan", "deutan", "tritan"))


# ---- 1. text contrast: every permitted text pair >= 4.5, and red text is not permitted ----
PAIRS = [("cream on ink", CREAM, INK), ("cream on slate dark", CREAM, SLATE_D), ("amber on ink", AMBER, INK),
         ("green on ink", GREEN, INK), ("slate light on ink", SLATE_L, INK), ("ink on amber", INK, AMBER),
         ("ink on green", INK, GREEN), ("cream on alert fill", CREAM, RED_FILL)]
for name, fg, bg in PAIRS:
    r = contrast(fg, bg)
    print(f"{r:5.2f}  {name}")
    assert r >= 4.5, f"{name}: {r:.2f} < 4.5"
for name, fg, bg in [("red text on ink", RED, INK), ("red text on slate dark", RED, SLATE_D)]:
    r = contrast(fg, bg)
    print(f"{r:5.2f}  {name} (forbidden)")
    assert r < 3.0, "red text would be readable; revisit the 'red is a fill' rule"

# ---- 2. livery vs livery and vs status colours, across vision types ----
names = list(LIVERY)
inner = min(worst(LIVERY[a], LIVERY[b]) for a, b in itertools.combinations(names, 2))
outer = min(worst(LIVERY[a], s) for a in names for s in (GREEN, AMBER, RED))
print(f"livery worst CIEDE2000: within set {inner:.1f}, against status {outer:.1f}")
assert inner >= 15 and outer >= 15

# ---- 3. tag patterns: 8 slots (0-3 departing, 4-7 arriving) + 1 unknown, pairwise Hamming distance >= 4 of 16 ----
pats = [lambda i, j: True, lambda i, j: i in (0, 3) or j in (0, 3), lambda i, j: (i + j) % 2 == 0,
        lambda i, j: j < 2,
        lambda i, j: i < 2, lambda i, j: i in (1, 2) or j in (1, 2), lambda i, j: (i + j) % 4 < 2,
        lambda i, j: i == j or i + j == 3,
        lambda i, j: j >= 2]   # 8: the unknown-flight tag (bottom bar)
bits = [[p(i, j) for j in range(4) for i in range(4)] for p in pats]
ham = min(sum(a != b for a, b in zip(x, y)) for x, y in itertools.combinations(bits, 2))
print("tag pattern minimum Hamming distance over 8 slots and the unknown tag:", ham)
assert ham >= 4
assert all(6 <= sum(b) <= 16 for b in bits), "a pattern is too sparse to read at 4 x 4"
# ---- 3b. character sub-palette (section 3.2): one skin colour, no clashes ----
SKIN = "#eaa56c"
HAIRS = ["#2a1c24", "#8b5a2b", "#d8b878", "#c0cbdc", "#5a3a2a"]
TOPS = ["#5a6988", "#8b9bb4", "#c0cbdc", "#e9d4d0", "#6b5b4a", "#4a4f5c"]
SCARF = "#bd6c4a"
reserved = {GREEN, AMBER, RED, RED_FILL, *LIVERY.values()}
chars = HAIRS + TOPS + [SKIN, SCARF]
assert SKIN not in TOPS and SKIN != SCARF, "a top or the scarf matches the skin colour"
assert not ({c.lower() for c in reserved} & {c.lower() for c in chars}), "character colour reuses a status or livery colour"
# Normal vision only: under protan or deutan vision brown hair and the red marks do converge, which is
# why the missed mark is a glyph (a Cream "!" on red) and never colour alone.
near = min(de2000(lab(h, "normal"), lab(r, "normal")) for h in HAIRS + TOPS for r in (RED_FILL, RED))
print(f"character colours vs red status (normal vision): worst CIEDE2000 {near:.1f}")
assert near >= 12, "a hair or clothing colour is too close to the alert red"
face = min(de2000(lab(h, "normal"), lab(SKIN, "normal")) for h in HAIRS + TOPS + [SCARF])
print(f"hair, tops and scarf vs the skin colour: worst CIEDE2000 {face:.1f}")
assert face >= 10, "hair or clothing is too close to the skin colour, so the face would merge"

# ---- 4. geometry and capacity ----
assert 2 + 4 * 72 + 3 * 4 + 2 == 304, "sidebar must fill the viewport height"
assert 4 * 7 + 3 == 31 and 1 + 6 * 4 + 5 + 1 == 31, "interior bay grids must total 31 tiles"
cap = lambda h, p=11: (h - 16) // p + 1
assert (cap(13 * 16), cap(12 * 16), cap(11 * 16)) == (18, 17, 15)
assert 3 * cap(12 * 16) >= round(60 * 2 / 3), "boarding queue must hold the pre-gate queue"
assert 4 * cap(12 * 16) >= 60, "gate waiting area must hold N = 60"
assert 2 * 86 == 172, "map bars: 2 px per passenger over 172 px"
print("capacities @11px: check-in", cap(208), "passport", cap(192), "security", cap(176))

# ---- 5. timing at 80x ----
real = lambda sim_s: sim_s / 80
assert (real(300), real(180), real(20), real(10)) == (3.75, 2.25, 0.25, 0.125)
assert abs(1 / 60 * 80 - 1.3333) < 1e-3, "one 60 fps frame is 1.33 simulated seconds"
assert 32 * 0.18 + 16 * 0.18 < 128 and 50 * 0.25 < 64, "animation pools are large enough"
# ---- 6. walking legs (section 5.3, rule 11) ----
GAIT_FRAME_MS, EASE_MS = 70, 140
assert 2 * GAIT_FRAME_MS == EASE_MS, "an easing must last exactly two gait frames"
assert 125 < EASE_MS, "at boarding a new slot opens every 125 ms, so motion must be continuous"
assert (208 - 16) // 14 + 1 == 14 and (192 - 16) // 14 + 1 == 13 and (176 - 16) // 14 + 1 == 12
assert 12 + 4 <= 16 and 11 + 5 == 16, "legs are rows 12..15, below the 11 rows that stay visible at pitch 11"
# ---- 7. floors (section 3.2, "Floors") ----
FLOOR_SETS = {
    "warm": ["#7a6563", "#826d6a", "#6c5a5a", "#8d7875", "#665353"],
    "cool": ["#56647f", "#5d6b87", "#4c5972", "#697894", "#48546b"],
    "dusk": ["#4a5670", "#505c77", "#424d65", "#5c6a85", "#3d475d"],
}
OUTLINE, SKIN_C = "#3f2631", "#eaa56c"
status_and_livery = [GREEN, AMBER, RED, RED_FILL] + list(LIVERY.values())
for name, tones in FLOOR_SETS.items():
    base = tones[0]
    for tn in tones[1:]:
        assert contrast(base, tn) < 1.35, f"{name}: floor detail too loud ({tn})"
    assert contrast(base, SKIN_C) >= 2.0, f"{name}: skin must stand out from the floor"
    assert contrast(base, OUTLINE) >= 1.5, f"{name}: sprite outline must stand out from the floor"
    for c in status_and_livery:
        assert all(tn.lower() != c.lower() for tn in tones), "a floor tone equals a status or livery colour"
    print(f"floor {name}: skin {contrast(base, SKIN_C):.1f}:1, outline {contrast(base, OUTLINE):.1f}:1, "
          f"loudest detail {max(contrast(base, t) for t in tones[1:]):.2f}:1")
# ---- 8. plane traffic and arrivals (sections 4.4 views 6 and 7, 5.3 rules 12 and 13) ----
SPEED = 80
phases = {"landing roll": 60, "taxi in": 300, "pushback": 180, "taxi out": 300, "take-off roll": 45,
          "approach": 600}    # illustrative simulated durations in seconds, not model values
for name, sim_s in phases.items():
    real = sim_s / SPEED
    assert real * 60 >= 20, f"{name}: {real:.2f} s real is under 20 frames, motion would not read"
print("aircraft phases at 80x:", {k: round(v / SPEED, 2) for k, v in phases.items()})
assert 12 * 16 + 2 * 16 == 14 * 16 and 4 * 16 == 64, "runway rows 12-13, strips rows 14-16, status rows 17-18"
PASS_LANE_H = 11 * 16          # rows 3..13, plus the in-service passenger on row 14
cap_pass = (PASS_LANE_H - 16) // 11 + 1
print(f"arrivals capacity @11px: passport lane {cap_pass}+1 (no baggage claim)")
assert cap_pass == 15
assert 14 * 16 + 16 == 15 * 16 and 15 * 16 + 32 == 17 * 16, "in-service row 14, booth rows 15-16, curb rows 17-18"
assert 7 * 16 >= 13 + len("AR502 DEPL 31/48") * 6, "arrival door label must fit its 7-tile bay"
assert 6 * 4 + 5 + 1 + 1 == 31, "six passport lanes on the passport grid"
# ---- 9. airside surfaces (section 3.2, "Airside surfaces") ----
AIRSIDE = {"grass": ["#34433f", "#3b4b46", "#2e3b38"], "concrete": ["#4a5262", "#515a6b", "#434b5a"],
           "asphalt": ["#373e4c", "#3d4554", "#323845"], "runway": ["#2a2e3a", "#30343f", "#252832"]}
for name, (base, lt, dk) in AIRSIDE.items():
    assert contrast(base, lt) < 1.35 and contrast(base, dk) < 1.35, f"{name}: grain too loud"
    assert contrast("#c0cbdc", base) >= 3.0, f"{name}: the aircraft body must stand out"
    assert contrast(CREAM, base) >= 4.5, f"{name}: Cream markings must read"
print("airside surfaces: aircraft body >= 3:1 and grain <= 1.35:1 on every surface")
print("all checks passed")
