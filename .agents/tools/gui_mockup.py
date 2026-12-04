#!/usr/bin/env python3
"""Render wireframe mock-ups of the GUI front end at the 640 x 360 virtual resolution.

This is the executable form of the layout in docs/gui/frontend-plan.md: every
coordinate below is a tile or pixel position quoted by that plan, and the script
asserts that regions do not overlap and that every queue fits its slot area.
It draws with rectangles and a 5 x 7 bitmap font (no external assets), so it
shows geometry and legibility, not final art.

Usage: python3 .agents/tools/gui_mockup.py OUTPUT_DIR
Needs Pillow. Writes <view>.png at 2x (nearest neighbour) for each of the six views.
"""
import os
import random
import sys

from PIL import Image, ImageDraw

W, H = 640, 360
T = 16
VX, VY, VW, VH = 0, 32, 496, 304          # main viewport; 31 x 19 tiles
SIDE_X, BOT_Y = 496, 336

# --- palette (see frontend-plan.md section 3.2) -----------------------------
OUT = "#3f2631"
INK = "#2a3040"
SLATE_D, SLATE_M, SLATE_L = "#3e4e6e", "#5a6988", "#8b9bb4"
CONCRETE, CREAM = "#c0cbdc", "#e9d4d0"
TAN_D, TAN_M, TAN_L = "#97695a", "#bd6c4a", "#eaa56c"
TARMAC = "#373e4c"
OK, WARN, ALERT, ALERT_FILL = "#84c669", "#fdbe53", "#c34b35", "#a63a2a"
LIVERY = ["#4477AA", "#882255", "#F4F1EA", "#B9A2E8"]     # blue, wine, ivory, lilac
FLIGHT_NAMES = ["FL104", "FL207", "FL311", "FL418"]
# character sub-palette (frontend-plan.md 3.2): clothing never uses status or livery hues
SKIN = TAN_L                                  # one standard skin colour, #eaa56c
HAIRS = ["#2a1c24", "#8b5a2b", "#d8b878", "#c0cbdc", "#5a3a2a"]       # black brown blond grey chestnut
TOPS = [SLATE_M, SLATE_L, CONCRETE, CREAM, "#6b5b4a", "#4a4f5c"]   # none match a skin tone
PANTS = [SLATE_D, TAN_D, "#4a4f5c"]
PACK = "#8b5a2b"
SHOE = SLATE_L


def shade(hexcol, delta):
    c = [max(0, min(255, int(hexcol[k:k + 2], 16) + delta)) for k in (1, 3, 5)]
    return "#%02x%02x%02x" % tuple(c)


def variant(pid):
    """Deterministic appearance from the passenger ID: a 32-bit finaliser, bit-sliced."""
    h = (pid * 2654435761) & 0xFFFFFFFF
    h ^= h >> 15
    h = (h * 2246822519) & 0xFFFFFFFF
    h ^= h >> 13
    return {"hstyle": (h >> 2) & 3, "hcol": ((h >> 4) & 0x3F) % 5,
            "top": ((h >> 10) & 0x3F) % 6, "tstyle": ((h >> 16) & 0x1F) % 3,
            "pants": ((h >> 21) & 0x1F) % 3, "acc": (h >> 26) & 3, "case": ((h >> 28) & 3) == 0, "beard": ((h >> 30) & 3) == 0}


# --- 5 x 7 font, 6 x 8 cell -------------------------------------------------
_G = {
    "A": "01110 10001 10001 11111 10001 10001 10001", "B": "11110 10001 10001 11110 10001 10001 11110",
    "C": "01110 10001 10000 10000 10000 10001 01110", "D": "11110 10001 10001 10001 10001 10001 11110",
    "E": "11111 10000 10000 11110 10000 10000 11111", "F": "11111 10000 10000 11110 10000 10000 10000",
    "G": "01110 10001 10000 10111 10001 10001 01111", "H": "10001 10001 10001 11111 10001 10001 10001",
    "I": "01110 00100 00100 00100 00100 00100 01110", "J": "00111 00010 00010 00010 00010 10010 01100",
    "K": "10001 10010 10100 11000 10100 10010 10001", "L": "10000 10000 10000 10000 10000 10000 11111",
    "M": "10001 11011 10101 10101 10001 10001 10001", "N": "10001 11001 10101 10011 10001 10001 10001",
    "O": "01110 10001 10001 10001 10001 10001 01110", "P": "11110 10001 10001 11110 10000 10000 10000",
    "Q": "01110 10001 10001 10001 10101 10010 01101", "R": "11110 10001 10001 11110 10100 10010 10001",
    "S": "01111 10000 10000 01110 00001 00001 11110", "T": "11111 00100 00100 00100 00100 00100 00100",
    "U": "10001 10001 10001 10001 10001 10001 01110", "V": "10001 10001 10001 10001 10001 01010 00100",
    "W": "10001 10001 10001 10101 10101 10101 01010", "X": "10001 10001 01010 00100 01010 10001 10001",
    "Y": "10001 10001 01010 00100 00100 00100 00100", "Z": "11111 00001 00010 00100 01000 10000 11111",
    "0": "01110 10001 10011 10101 11001 10001 01110", "1": "00100 01100 00100 00100 00100 00100 01110",
    "2": "01110 10001 00001 00010 00100 01000 11111", "3": "11110 00001 00001 01110 00001 00001 11110",
    "4": "00010 00110 01010 10010 11111 00010 00010", "5": "11111 10000 11110 00001 00001 10001 01110",
    "6": "00110 01000 10000 11110 10001 10001 01110", "7": "11111 00001 00010 00100 01000 01000 01000",
    "8": "01110 10001 10001 01110 10001 10001 01110", "9": "01110 10001 10001 01111 00001 00010 01100",
    ":": "00000 00100 00100 00000 00100 00100 00000", "-": "00000 00000 00000 01110 00000 00000 00000",
    "+": "00000 00100 00100 11111 00100 00100 00000", "/": "00001 00001 00010 00100 01000 10000 10000",
    "!": "00100 00100 00100 00100 00100 00000 00100", ".": "00000 00000 00000 00000 00000 01100 01100",
    "%": "11001 11010 00010 00100 01000 01011 10011", ">": "10000 01000 00100 00010 00100 01000 10000",
    " ": "00000 00000 00000 00000 00000 00000 00000",
}
FONT = {k: v.split() for k, v in _G.items()}


class Canvas:
    def __init__(self):
        self.img = Image.new("RGB", (W, H), INK)
        self.d = ImageDraw.Draw(self.img)
        self.claims = []        # (name, x, y, w, h) regions that must not overlap

    def rect(self, x, y, w, h, fill, outline=None):
        if w <= 0 or h <= 0:
            return
        self.d.rectangle([x, y, x + w - 1, y + h - 1], fill=fill, outline=outline)

    def text(self, x, y, s, col=CREAM):
        for i, ch in enumerate(s):
            for ry, row in enumerate(FONT.get(ch, FONT[" "])):
                for rx, bit in enumerate(row):
                    if bit == "1":
                        self.d.point((x + i * 6 + rx, y + ry), fill=col)
        return len(s) * 6

    def claim(self, name, x, y, w, h):
        assert x >= 0 and y >= 0 and x + w <= W and y + h <= H, f"{name} leaves the canvas"
        for (n2, x2, y2, w2, h2) in self.claims:
            if x < x2 + w2 and x2 < x + w and y < y2 + h2 and y2 < y + h:
                raise AssertionError(f"overlap: {name} {(x, y, w, h)} vs {n2} {(x2, y2, w2, h2)}")
        self.claims.append((name, x, y, w, h))

    def pill(self, x, y, s, fill, fg):
        w = len(s) * 6 + 4
        self.rect(x, y, w, 10, fill, OUT)
        self.text(x + 2, y + 1, s, fg)
        return w

    def tag(self, x, y, slot, grey=False):
        """6 x 6 flight tag: 1 px outline, 4 x 4 interior pattern keyed by flight slot."""
        self.rect(x, y, 6, 6, OUT)
        col = SLATE_L if grey else LIVERY[slot]
        for j in range(4):
            for i in range(4):
                on = [True, i in (0, 3) or j in (0, 3), (i + j) % 2 == 0, j < 2][slot]
                if on:
                    self.d.point((x + 1 + i, y + 1 + j), fill=col)

    def bigtag(self, x, y, slot, scale=3):
        """Flight sign: the 4 x 4 pattern enlarged, for bay pillars."""
        self.rect(x, y, 4 * scale + 2, 4 * scale + 2, OUT)
        for j in range(4):
            for i in range(4):
                if [True, i in (0, 3) or j in (0, 3), (i + j) % 2 == 0, j < 2][slot]:
                    self.rect(x + 1 + i * scale, y + 1 + j * scale, scale, scale, LIVERY[slot])

    def passenger(self, x, y, pid, slot, missed=False, gait=0, back=False):
        """16 x 16 passenger. Head, hair, face, shoulders and tag lie in the top 11 rows, so an
        11 px queue pitch keeps every identity cue; legs, shoes and the suitcase are detail only.
        gait: 0 stand, 1 left leg lifted, 2 right leg lifted. back: the back-facing frame."""
        v = variant(pid)
        skin, hair = SKIN, HAIRS[v["hcol"]]
        top, pants = TOPS[v["top"]], PANTS[v["pants"]]
        dark_skin = shade(skin, -45)

        def px(dx, dy, c):
            self.d.point((x + dx, y + dy), fill=c)

        def box(dx, dy, w, h, c):
            self.rect(x + dx, y + dy, w, h, c)

        if v["acc"] == 1 and not back:                      # backpack behind the body
            box(1, 8, 3, 5, OUT)
            box(2, 9, 2, 3, PACK)
        if v["case"]:                                       # rolling suitcase (lower, may be hidden)
            box(12, 11, 4, 5, OUT)
            box(13, 12, 2, 3, SLATE_L)
        if gait == 0:                                       # legs together
            legs = ((4, False), (8, False))
        elif gait == 1:                                     # left leg out and lifted, right planted
            legs = ((3, True), (9, False))
        else:                                               # right leg out and lifted, left planted
            legs = ((3, False), (9, True))
        for lx, lift in legs:                               # a lifted leg is two rows shorter
            box(lx, 12, 4, 2 if lift else 4, OUT)
            box(lx + 1, 12, 2, 1 if lift else 2, pants)
            box(lx + 1, 13 if lift else 14, 2, 1, SHOE)
        box(3, 7, 10, 6, OUT)                               # torso outline
        box(4, 8, 8, 4, top)
        box(4, 8, 1, 4, shade(top, -28))                    # sleeves
        box(11, 8, 1, 4, shade(top, -28))
        px(4, 11, skin)                                     # hands
        px(11, 11, skin)
        if v["tstyle"] == 1:                                # horizontal stripe
            box(5, 10, 6, 1, shade(top, 38))
        elif v["tstyle"] == 2 and not back:                 # open collar
            px(7, 8, skin)
            px(8, 8, skin)
            px(6, 8, shade(top, 38))
            px(9, 8, shade(top, 38))
        if v["acc"] == 1:
            if back:                                        # backpack seen from behind
                box(5, 8, 6, 4, PACK)
                box(5, 8, 6, 1, shade(PACK, 30))
            else:                                           # straps on the chest
                for dy in (9, 10):
                    px(5, dy, PACK)
                    px(10, dy, PACK)
        if v["acc"] == 3:                                   # scarf
            box(5, 7, 6, 1, TAN_M)
            if not back:
                px(5, 8, TAN_M)
        box(4, 0, 8, 8, OUT)                                # head outline
        box(5, 1, 6, 6, skin)
        hs = v["hstyle"]
        if back:                                            # back of the head: no face details
            box(5, 1, 6, 5, hair)
            box(6, 6, 4, 1, skin)
            if hs == 2:
                box(4, 1, 8, 2, shade(top, -40))
                box(5, 3, 6, 1, shade(top, -70))
            elif hs == 3:
                box(7, 3, 2, 4, shade(hair, -25))
        else:
            if hs == 0:                                     # short hair
                box(5, 1, 6, 2, hair)
                px(5, 3, hair)
                px(10, 3, hair)
            elif hs == 1:                                   # long hair
                box(5, 1, 6, 2, hair)
                box(5, 3, 1, 4, hair)
                box(10, 3, 1, 4, hair)
            elif hs == 2:                                   # cap with brim
                box(4, 1, 8, 2, shade(top, -40))
                box(4, 3, 8, 1, shade(top, -70))
            else:                                           # ponytail
                box(5, 1, 6, 2, hair)
                box(12, 2, 1, 4, hair)
            if v["acc"] == 2:                               # glasses: dark bar, light lenses
                box(5, 4, 6, 1, OUT)
                px(6, 4, CREAM)
                px(9, 4, CREAM)
            else:                                           # eyes
                px(6, 4, OUT)
                px(9, 4, OUT)
            if v["beard"]:                                  # beard covers the chin and mouth
                box(5, 6, 6, 1, hair)
                px(5, 5, hair)
                px(10, 5, hair)
            else:
                px(7, 6, dark_skin)                         # mouth
                px(8, 6, dark_skin)
        self.tag(x + 10, y + 5, slot, grey=missed)
        if missed:                                          # persistent: red corner mark, grey tag
            box(0, 0, 3, 5, ALERT)
            box(1, 0, 1, 3, CREAM)
            px(1, 4, CREAM)


# --- queue geometry (pure functions: these are what gui_layout.c must provide) ----
PITCH_FULL, PITCH_MIN = 16, 11


def visible_cap(height):
    return (height - T) // PITCH_MIN + 1


def pitch_for(n, height):
    """Smallest compression that fits n sprites; 16 px up to 11 sprites, down to 11 px."""
    if n <= 1:
        return PITCH_FULL
    p = min(PITCH_FULL, (height - T) // (n - 1))
    return max(PITCH_MIN, p)


def lane_slots(n, height, shown_cap=None):
    """Return (pitch, [slot offsets], overflow) for a column of n passengers, head at top."""
    cap = visible_cap(height) if shown_cap is None else shown_cap
    shown = n if n <= cap else cap - 1          # last slot becomes the +N pill
    p = pitch_for(max(shown, 1), height)
    return p, [i * p for i in range(shown)], n - shown if n > cap else 0


def draw_queue(cv, x, y, height, plist, name):
    n = len(plist)
    p, offs, over = lane_slots(n, height)
    cv.claim(name, x, y, T, height)
    # painter's order: head first, tail last so every head stays visible
    for (pid, slot, missed), off in zip(plist, offs):
        walking = pid % 6 == 0                       # mock-up only: previews the moving state
        cv.passenger(x, y + off, pid, slot, missed, gait=1 + (pid // 6) % 2 if walking else 0, back=walking)
    if over:
        py = y + (len(offs)) * p
        assert py + 10 <= y + height + 1, f"{name}: overflow pill leaves the lane"
        cv.pill(x - 4, min(py + 3, y + height - 10), f"+{over}", SLATE_D, CREAM)


def serpentine(cv, x, y, height, plist, name, cols=3):
    """Boarding queue: slot 0 top of column 0 down, then column 1 bottom up, column 2 top down."""
    per = visible_cap(height)
    cap = per * cols
    cv.claim(name, x, y, cols * T, height)
    n = len(plist)
    shown = n if n <= cap else cap - 1
    for i, (pid, slot, missed) in enumerate(plist[:shown]):
        c, r = divmod(i, per)
        row = r if c % 2 == 0 else per - 1 - r
        cv.passenger(x + c * T, y + row * PITCH_MIN, pid, slot, missed)
    if n > cap:
        cv.pill(x + 2 * T - 6, y + height - 12, f"+{n - shown}", SLATE_D, CREAM)


# --- synthetic state ------------------------------------------------------------
def make_state(seed=7):
    rnd = random.Random(seed)
    nid = [0]

    def pax(slot, missed=False):
        nid[0] += 1
        return (nid[0], slot, missed)

    st = {"checkin": [], "passport": [], "security": [], "board": [], "lounge": []}
    for slot, ln in enumerate([[5, 3, 4], [9, 7, 8], [2, 1, 2], [14, 12, 13]]):
        st["checkin"].append([[pax(slot) for _ in range(n)] for n in ln])
    for ln in [4, 7, 3, 9, 5, 2]:
        st["passport"].append([pax(rnd.randrange(4), rnd.random() < 0.08) for _ in range(ln)])
    for ln in [2, 4, 0, 1]:
        st["security"].append([pax(rnd.randrange(4)) for _ in range(ln)])
    for slot, ln in enumerate([22, 5, 40, 0]):
        st["board"].append([pax(slot) for _ in range(ln)])
    for slot, ln in enumerate([30, 60, 18, 8]):
        st["lounge"].append([pax(slot) for _ in range(ln)])
    return st


# --- HUD ------------------------------------------------------------------------
TABS = ["1:MAP", "2:CHK", "3:PAS", "4:SEC", "5:GATE"]


def hud(cv, active):
    cv.claim("top bar", 0, 0, W, 32)
    cv.claim("sidebar", SIDE_X, 32, 144, 304)
    cv.claim("bottom strip", 0, BOT_Y, W, 24)
    cv.rect(0, 0, W, 31, INK)
    cv.rect(0, 31, W, 1, SLATE_D)
    x = 6
    cv.text(x, 6, "SIM 03:42", CREAM)
    cv.text(x, 18, "80X", SLATE_L)
    x = 78
    cv.pill(x, 6, "LIVE", OK, INK)
    x = 130
    for i, label in enumerate(TABS):
        w = len(label) * 6 + 10
        sel = i == active
        cv.rect(x, 5, w, 22, SLATE_D if sel else INK, CREAM if sel else SLATE_D)
        cv.text(x + 5, 12, label, CREAM if sel else SLATE_L)
        x += w + 4
    cv.text(x + 14, 6, "PAX 188", CREAM)
    cv.text(x + 14, 18, "BRD 41  MIS 3", CREAM)
    assert x + 14 + 13 * 6 <= W - 4, "top bar overflows"
    cv.rect(SIDE_X, 32, 144, 304, INK)
    states = [("CHK-IN", OK, INK, "CHK T-11M"), ("BOARD", OK, INK, "GATE T-24M"),
              ("SCHED", SLATE_D, CREAM, "OPENS T-62M"), ("BOARD", OK, INK, "GATE T-09M")]
    for i, (st, fill, fg, cd) in enumerate(states):
        y = 34 + i * 76
        cv.rect(SIDE_X + 2, y, 140, 72, INK, SLATE_D)
        cv.tag(SIDE_X + 6, y + 3, i)
        cv.text(SIDE_X + 15, y + 3, FLIGHT_NAMES[i], CREAM)
        cv.text(SIDE_X + 49, y + 3, "03:00", SLATE_L)
        cv.pill(SIDE_X + 90, y + 2, st, fill, fg)
        cv.text(SIDE_X + 6, y + 17, cd, ALERT_FILL and (WARN if i == 3 else CREAM))
        bx, by = SIDE_X + 6, y + 31
        cv.rect(bx, by, 130, 7, OUT)
        n, b, m, sysn = 48, [14, 20, 0, 31][i], [2, 0, 0, 1][i], [20, 14, 0, 9][i]
        segs = [(b, OK), (sysn, LIVERY[i]), (m, ALERT)]
        cx = bx + 1
        for cnt, col in segs:
            w = round(cnt / n * 128) if cnt else 0
            if cnt and w == 0:
                w = 1
            cv.rect(cx, by + 1, w, 5, col)
            cx += w
        cv.text(SIDE_X + 6, y + 42, f"N:{n}  B:{b}", CREAM)
        if m:
            cv.pill(SIDE_X + 78, y + 40, f"M:{m}", ALERT_FILL, CREAM)
        else:
            cv.text(SIDE_X + 78, y + 42, "M:0", SLATE_L)
        cv.text(SIDE_X + 6, y + 54, "C12 P6 S4 L12 Q3", SLATE_L)
    cv.rect(0, BOT_Y, W, 24, INK)
    cv.rect(0, BOT_Y, W, 1, SLATE_D)
    cv.text(6, BOT_Y + 8, "HOVER: PAX 0142  FL207  PASSPORT 3  WAIT 1:20", SLATE_L)
    lx = 380
    for i in range(4):
        cv.tag(lx, BOT_Y + 9, i)
        cv.text(lx + 8, BOT_Y + 8, "ABCD"[i], CREAM)
        lx += 24
    cv.rect(lx + 4, BOT_Y + 8, 8, 8, SLATE_D, OUT)
    cv.text(lx + 14, BOT_Y + 8, "MISSED", CREAM)


def banner(cv, text, slot):
    """Banner sits in viewport row 0 only: (64, 32, 368, 16), tile aligned."""
    cv.claim("banner", 64, 32, 368, 16)
    cv.rect(64, 32, 368, 16, ALERT_FILL if "CLOSES" in text else SLATE_D, OUT)
    cv.tag(70, 37, slot)
    cv.text(82, 36, text, CREAM)



# --- floors: two close tones per hall, tile grout, flecks, wear along lanes -------------
FLOORS = {   # base, alt (checker), grout, fleck-light, fleck-dark
    "warm": ("#7a6563", "#826d6a", "#6c5a5a", "#8d7875", "#665353"),
    "cool": ("#56647f", "#5d6b87", "#4c5972", "#697894", "#48546b"),
    "dusk": ("#4a5670", "#505c77", "#424d65", "#5c6a85", "#3d475d"),
}


def floor(cv, tx, ty, tw, th, kind):
    """Detailed floor for tile rect (tx, ty, tw, th): checker of two close tones, 1 px grout on
    the tile edges, 2-3 deterministic flecks per tile."""
    base, alt, grout, fl, fd = FLOORS[kind]
    for j in range(th):
        for i in range(tw):
            x0, y0 = VX + (tx + i) * T, VY + (ty + j) * T
            cv.rect(x0, y0, T, T, base if (i + j) % 2 == 0 else alt)
            cv.rect(x0, y0 + T - 1, T, 1, grout)                  # grout, bottom and right
            cv.rect(x0 + T - 1, y0, 1, T, grout)
            h = (tx + i) * 73856093 ^ (ty + j) * 19349663
            for n in range(3):
                h = (h * 1103515245 + 12345) & 0x7FFFFFFF
                fx, fy = 1 + (h >> 4) % 13, 1 + (h >> 12) % 13
                cv.d.point((x0 + fx, y0 + fy), fill=fl if n < 2 else fd)


# --- views ----------------------------------------------------------------------
def tile(cv, tx, ty, tw, th, fill, outline=None):
    cv.rect(VX + tx * T, VY + ty * T, tw * T, th * T, fill, outline)


def px(tx, ty):
    return VX + tx * T, VY + ty * T


def one_line_header(cv, x, y, w, slot, text):
    cv.rect(x, y, w, T, SLATE_D, OUT)
    cv.tag(x + 2, y + 5, slot)
    cv.text(x + 10, y + 4, text, CREAM)
    assert 10 + len(text) * 6 <= w, f"header text overflows: {text}"


def view_checkin(cv, st):
    floor(cv, 0, 0, 31, 19, "warm")
    tile(cv, 0, 0, 31, 1, SLATE_M)
    tile(cv, 0, 17, 31, 2, CONCRETE)
    for k in range(4):
        bx = 8 * k
        if k < 3:
            tile(cv, bx + 7, 1, 1, 18, SLATE_D)
        x0, _ = px(bx, 0)
        cv.claim(f"chk header {k}", x0, VY + T, 7 * T, T)
        one_line_header(cv, x0, VY + T, 7 * T, k, f"{FLIGHT_NAMES[k]} OPEN T-11M")
        tile(cv, bx, 2, 1, 16, SLATE_M)                       # livery pillar
        cv.bigtag(x0 + 1, VY + 2 * T + 2, k)
        for ln in range(3):
            lx = x0 + T + ln * 2 * T
            ly = VY + 2 * T
            cv.rect(lx, ly, T, T, TAN_M, OUT)                 # desk
            cv.rect(lx + 2, ly + 12, 12, 2, OUT)              # service bar track on desk face
            cv.rect(lx + 3, ly + 12, 5, 2, OK)
            cv.rect(lx + T, ly, T, T, SLATE_M, OUT)           # conveyor
            plist = st["checkin"][k][ln]
            if plist:
                cv.passenger(lx, ly + T, *plist[0])           # in service
            draw_queue(cv, lx, VY + 4 * T, 13 * T, plist[1:], f"chk q {k}.{ln}")


def view_passport(cv, st):
    floor(cv, 0, 0, 31, 19, "cool")
    tile(cv, 0, 0, 31, 1, SLATE_M)
    tile(cv, 0, 17, 31, 2, CONCRETE)
    for k in range(6):
        bx = 1 + 5 * k
        if k < 5:
            tile(cv, bx + 4, 1, 1, 16, SLATE_D)
        x0, _ = px(bx, 0)
        cv.claim(f"pas header {k}", x0, VY + T, 4 * T, T)
        cv.rect(x0, VY + T, 4 * T, T, SLATE_D, OUT)
        cv.text(x0 + 4, VY + T + 4, f"P{k + 1}", CREAM)
        cv.rect(x0 + 52, VY + T + 4, 8, 8, OK if st["passport"][k] else SLATE_M, OUT)
        cv.rect(x0 + 16, VY + 2 * T, 32, 32, TAN_D, OUT)      # booth
        cv.rect(x0 + 20, VY + 2 * T + 3, 24, 12, CONCRETE, OUT)
        cv.rect(x0 + 18, VY + 2 * T + 25, 28, 2, OUT)         # service bar track
        cv.rect(x0 + 19, VY + 2 * T + 25, 10, 2, OK)
        plist = st["passport"][k]
        if plist:
            cv.passenger(x0 + 24, VY + 4 * T, *plist[0])
        draw_queue(cv, x0 + 24, VY + 5 * T, 12 * T, plist[1:], f"pas q {k}")


def view_security(cv, st):
    floor(cv, 0, 0, 31, 19, "cool")
    tile(cv, 0, 0, 31, 1, SLATE_M)
    tile(cv, 0, 17, 31, 2, CONCRETE)
    for k in range(4):
        bx = 8 * k
        if k < 3:
            tile(cv, bx + 7, 1, 1, 16, SLATE_D)
        x0, _ = px(bx, 0)
        cv.claim(f"sec header {k}", x0, VY + T, 7 * T, T)
        cv.rect(x0, VY + T, 7 * T, T, SLATE_D, OUT)
        cv.text(x0 + 6, VY + T + 4, f"SEC {k + 1}", CREAM)
        busy = bool(st["security"][k])
        cv.rect(x0 + 7 * T - 14, VY + T + 4, 8, 8, OK if busy else SLATE_M, OUT)
        cv.rect(x0 + 8, VY + 2 * T, 32, 48, SLATE_M, OUT)     # x-ray tunnel
        cv.rect(x0 + 14, VY + 2 * T + 20, 20, 8, INK, OUT)
        cv.rect(x0 + 49, VY + 2 * T + 4, 14, 44, SLATE_D, OUT)  # arch
        cv.rect(x0 + 54, VY + 2 * T + 6, 4, 3, OK)
        cv.rect(x0 + 72, VY + 3 * T, 32, 16, TAN_M, OUT)      # tray table
        plist = st["security"][k]
        if plist:
            cv.passenger(x0 + 48, VY + 5 * T, *plist[0])
        draw_queue(cv, x0 + 48, VY + 6 * T, 11 * T, plist[1:], f"sec q {k}")


def view_gate(cv, st):
    floor(cv, 0, 0, 31, 19, "cool")
    tile(cv, 0, 0, 31, 3, TARMAC)
    tile(cv, 0, 18, 31, 1, CONCRETE)
    for k in range(4):
        bx = 8 * k
        if k < 3:
            tile(cv, bx + 7, 0, 1, 19, SLATE_D)
        x0, _ = px(bx, 0)
        cv.claim(f"gate header {k}", x0, VY + 3 * T, 7 * T, T)
        cv.rect(x0 + 40, VY + 8, 64, 32, CONCRETE, OUT)       # aircraft nose
        cv.rect(x0 + 4, VY + 20, 32, 8, SLATE_M, OUT)         # jetway
        cv.text(x0 + 4, VY + 18, f"G{k + 1}", CREAM)
        one_line_header(cv, x0, VY + 3 * T, 7 * T, k, f"{FLIGHT_NAMES[k]} BOARD T-{[24, 9, 31, 0][k]}M")
        cv.rect(x0, VY + 4 * T, 3 * T, 2 * T - 4, TAN_M, OUT)           # podium above head column
        floor(cv, 8 * k, 6, 3, 12, "dusk")                              # queue floor (darker)
        cv.rect(x0 + 3 * T - 1, VY + 6 * T, 2, 12 * T, OUT)             # rope between queue and lounge
        # boarding queue (3 columns, serpentine) and lounge (4 columns, dense)
        serpentine(cv, x0, VY + 6 * T, 12 * T, st["board"][k], f"board q {k}")
        lounge = st["lounge"][k]
        per = visible_cap(12 * T)
        cv.claim(f"lounge {k}", x0 + 3 * T, VY + 6 * T, 4 * T, 12 * T)
        assert len(lounge) <= 4 * per, "lounge overflows"
        for i, p in enumerate(lounge):
            c, r = i % 4, i // 4
            cv.passenger(x0 + 3 * T + c * T, VY + 6 * T + r * PITCH_MIN, *p)


def view_map(cv, st):
    tile(cv, 0, 0, 31, 19, TARMAC)
    tile(cv, 0, 0, 2, 19, "#4a4f5c")
    spec = [("1 CHECK-IN", 2, 6, "checkin"), ("2 PASSPORT", 9, 5, "passport"),
            ("3 SECURITY", 15, 5, "security"), ("4 GATES", 21, 6, "board")]
    for name, tx, tw, key in spec:
        x0, y0 = px(tx, 2)
        cv.claim(f"building {name}", x0, y0, tw * T, 15 * T)
        cv.rect(x0, y0, tw * T, 15 * T, SLATE_M, OUT)
        cv.rect(x0 + 2, y0 + 2, tw * T - 4, T, SLATE_D)
        cv.text(x0 + 6, y0 + 6, name, CREAM)
        lanes = st[key]
        if key == "checkin":
            groups = [[lanes[f][i] for i in range(3)] for f in range(4)]
            flat = [(l, f) for f, g in enumerate(groups) for l in g]
            bw, gap = 5, 1
        elif key == "passport":
            flat = [(l, None) for l in lanes]
            bw, gap = 8, 4
        elif key == "security":
            flat = [(l, None) for l in lanes]
            bw, gap = 8, 4
        else:
            flat = []
            for f in range(4):
                flat.append((st["board"][f], f))
                flat.append((st["lounge"][f], f))
            bw, gap = 5, 3
        bx = x0 + 8
        base = y0 + 15 * T - 24
        for li, (plist, flight) in enumerate(flat):
            lx = bx + li * (bw + gap) + (li // 3) * 4 * (key == "checkin") + (li // 2) * 4 * (key == "board")
            assert lx + bw + 1 <= x0 + tw * T - 3, f"{name}: bar {li} leaves the building"
            cv.rect(lx + bw // 2 - 1, y0 + T + 8, 3, 3, OK if plist else SLATE_D)   # server LED
            h = min(len(plist) * 2, 172)
            cv.rect(lx - 1, base - 172 - 1, bw + 2, 174, INK, OUT)
            for tick in range(20, 172, 20):                          # one tick per 10 passengers
                cv.rect(lx - 1, base - tick, 2, 1, SLATE_L)
            cy = base
            for slot in range(4):
                cnt = sum(1 for (_, s, _) in plist if s == slot)
                if cnt:
                    cv.rect(lx, cy - cnt * 2, bw, cnt * 2, LIVERY[slot])
                    cy -= cnt * 2
        total = sum(len(p) for p, _ in flat)
        cv.text(x0 + 6, y0 + 15 * T - 16, f"Q {total}", CREAM)
        if key == "security":
            cv.pill(x0 + tw * T - 14, y0 - 12, "!", ALERT_FILL, CREAM)
    for tx in (8, 14, 20):                                     # concourses: flow chevrons
        x0, y0 = px(tx, 8)
        cv.rect(x0, y0, T, 3 * T, "#4a4f5c")
        for i in range(3):
            cv.text(x0 + 5, y0 + 6 + i * 16, ">", CREAM)
    for k in range(4):                                         # apron stands
        x0, y0 = px(27, 2 + 4 * k)
        cv.claim(f"stand {k}", x0, y0, 4 * T, 4 * T)
        cv.rect(x0, y0 + 8, T, 8, SLATE_M, OUT)                # jetway stub
        cv.rect(x0 + T, y0 + 4, 48, 32, CONCRETE, OUT)         # plane 48 x 32
        cv.rect(x0 + 52, y0 + 16, 8, 6, LIVERY[k], OUT)
        cv.text(x0 + 4, y0 + 40, FLIGHT_NAMES[k], CREAM)


VIEWS = [("map", view_map, 0), ("checkin", view_checkin, 1), ("passport", view_passport, 2),
         ("security", view_security, 3), ("gate", view_gate, 4)]


def render(name, fn, active, st, out_dir, with_banner=True):
    cv = Canvas()
    cv.claim("viewport", VX, VY, VW, VH)
    # viewport content is claimed in finer regions by the views; drop the coarse claim
    cv.claims.pop()
    fn(cv, st)
    hud(cv, active)
    if with_banner:
        banner(cv, f"{FLIGHT_NAMES[0]} CHECK-IN CLOSES T-15M", 0)
    path = os.path.join(out_dir, f"{name}.png")
    cv.img.resize((W * 2, H * 2), Image.NEAREST).save(path)
    return path


def render_sheet(out_dir):
    """Variant sheet at 4x: 16 appearances, one flight's four tags, full versus compressed queue."""
    cv = Canvas()
    cv.rect(0, 0, W, H, INK)
    cv.text(4, 3, "PASSENGER VARIANTS 16X16", CREAM)
    for n in range(16):
        cv.passenger(4 + (n % 8) * 40, 16 + (n // 8) * 26, n + 1, n % 4)
    cv.text(4, 70, "PITCH 16", SLATE_L)
    cv.text(100, 70, "PITCH 11", SLATE_L)
    for n in range(6):
        cv.passenger(10, 80 + n * 16, 40 + n, n % 4)
        cv.passenger(106, 80 + n * 11, 40 + n, n % 4)
    cv.text(180, 70, "MISSED / FLIGHT TAGS", SLATE_L)
    cv.passenger(184, 80, 12, 0, missed=True)
    for k in range(4):
        cv.passenger(212 + k * 20, 80, 12, k)
    cv.text(180, 108, "GAIT: STAND  A  B", SLATE_L)
    for row, back in enumerate((False, True)):
        for g in range(3):
            cv.passenger(184 + g * 40, 118 + row * 22, 23, 1, gait=g, back=back)
    cv.text(184 + 3 * 40, 126, "FRONT", SLATE_L)
    cv.text(184 + 3 * 40, 148, "BACK", SLATE_L)
    crop = cv.img.crop((0, 0, 336, 190)).resize((336 * 4, 190 * 4), Image.NEAREST)
    path = os.path.join(out_dir, "passengers.png")
    crop.save(path)
    seen = {bytes(cv_top(i)) for i in range(1, 241)}
    print(path, "| distinct top-11-row appearances among ids 1..240:", len(seen))
    return len(seen)


def cv_top(pid):
    """Top 11 rows of passenger `pid` as raw bytes, to count visually distinct sprites."""
    c = Canvas()
    c.rect(0, 0, 16, 16, INK)
    c.passenger(0, 0, pid, 0)
    return c.img.crop((0, 0, 16, 11)).tobytes()


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out, exist_ok=True)
    state = make_state()
    for nm, fn, act in VIEWS:
        print(render(nm, fn, act, state, out))
    distinct = render_sheet(out)
    assert distinct >= 200, "too many passengers look identical in the top 11 rows"
    print("capacity @11px:", {h: visible_cap(h) for h in (13 * T, 12 * T, 11 * T)})
    print("all overlap and fit assertions passed")
