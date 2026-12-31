"""Bobcat hero. Run in Blender with --background --python-exit-code 1 --python
render_bobcat_blender.py -- [--frames 24,68,118,154,188,230].

Importable without Blender. All coordinates in the construction drawings use
64 divisions per Blender unit, with X across the track, Y away and Z up.
Projection, mesh inspection and rendering share the same rigid transforms.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from functools import lru_cache
from math import cos, pi, radians, sin, sqrt
from pathlib import Path
import sys

try:
    import bpy
    from mathutils import Matrix
except ImportError:
    bpy = None

WIDTH, HEIGHT, FPS, TOTAL_FRAMES = 840, 276, 18, 270
BG = "#0f172a"
LENS, SENSOR_WIDTH = 68., 36.
YAW, PITCH = radians(12.5), radians(19)
UNIT = 64.
DISTANCE = WIDTH * LENS / (SENSOR_WIDTH * UNIT)
TARGET = (0., 0., 0.)
Vec = tuple[float, float, float]


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def mul(v, k):
    return tuple(x * k for x in v)


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    x, y, z = a
    u, v, w = b
    return y*w-z*v, z*u-x*w, x*v-y*u


def length(v):
    return sqrt(dot(v, v))


def unit(v):
    return mul(v, 1 / length(v))


def rotate(axes, v):
    return tuple(dot(row, v) for row in zip(*axes))


X, Y, Z = (1., 0., 0.), (0., 1., 0.), (0., 0., 1.)
RIGHT = (cos(YAW), -sin(YAW), 0.)
BACK = (sin(YAW), cos(YAW), 0.)
FORWARD = sub(mul(BACK, cos(PITCH)), mul(Z, sin(PITCH)))
UP = cross(RIGHT, FORWARD)
CAMERA = sub(TARGET, mul(FORWARD, DISTANCE))


def world(p):
    return add(TARGET, mul(rotate((RIGHT, BACK, Z), p), 1 / UNIT))


def project_world_to_pixel(x, y, z, width=WIDTH, height=HEIGHT):
    """Top-left pixel coordinates, horizontal sensor fit and square pixels."""
    delta = sub((x, y, z), CAMERA)
    depth = dot(delta, FORWARD)
    if depth <= 0:
        raise ValueError("Point behind camera")
    scale = width * LENS / (SENSOR_WIDTH * depth)
    return width/2 + scale*dot(delta, RIGHT), height/2 - scale*dot(delta, UP)


def project(point):
    return project_world_to_pixel(*world(point))


@dataclass(frozen=True)
class Mount:
    origin: Vec
    yaw: float = 0.

    @property
    def axes(self):
        a = radians(self.yaw)
        return (cos(a), sin(a), 0.), (-sin(a), cos(a), 0.), Z

    def at(self, x=0., y=0., z=0.):
        return add(self.origin, rotate(self.axes, (x, y, z)))


LEFT = Mount((-277., 0., 0.), 22)
DECK = Mount((-25., 0., 0.), 13)
PRISM = Mount((-25., 42., 37.), 13)
GATE = Mount((117., 0., -8.), -39)
BAY = Mount((297., 0., 0.), 11)
LEFT_X = project(LEFT.origin)[0]
CENTER_X = project(DECK.at(53, 0, 0))[0]
PRISM_X = project(PRISM.origin)[0]
GATE_X, GATE_Y = project(GATE.origin)
RIGHT_X = project(BAY.origin)[0]
OUTPUT_X, OUTPUT_CENTER_Y = project(BAY.at(0, -22, -10))

TARGET_LLR = (1., -.85, .95, .90, -.90, 1., -.80, .95)
WEAK_LLR = (.78, -.68, -.55, .72, -.70, -.48, -.62, .82)
STATIC_LLR = (-.66, .93, .49, -.86, .67, -.47, -.81, .55)
ERRORS = (2, 5)
BAR_PITCH, CONFIDENCE = 19., 46.


def smootherstep(t):
    t = max(0., min(1., t))
    return t*t*t*(t*(t*6 - 15) + 10)


def ease(f, a, b):
    return smootherstep((f-a) / (b-a))


def mix(a, b, t):
    return a + (b-a)*t


def dock(t, overshoot=.05, peak=.76):
    """Quintic approach followed by one damped lobe, C2 at contact and rest."""
    return (1 + overshoot)*ease(t, 0, peak) - overshoot*ease(t, peak, 1)


@dataclass(frozen=True)
class Motion:
    frame: int
    noise: bool
    sled: Mount
    span: float
    amplitude: float
    heights: tuple
    repairs: tuple
    beams: tuple
    warnings: float
    muted: float
    lock: float
    reject: float
    shutter: float
    passed: float
    halo: float
    trim: float
    blocks: tuple


def timeline(f: int) -> Motion:
    """Absolute evaluation. Holds include both endpoints and need no preroll."""
    if not 0 <= f < TOTAL_FRAMES:
        raise ValueError(f"Frame {f} outside 0..{TOTAL_FRAMES-1}")
    noise = f < 96
    leave = ease(f, 172, 197)
    # Fit the full packet inside both projected lips of the angled gate.
    align = ease(f, 176, 188)
    if noise:
        travel = ease(f, 10, 46)
        # Finish the visible drop and rejection pulse before the frozen hold.
        drop = ease(f, 50, 58)
        x = mix(LEFT.origin[0], 1, travel) - 16*ease(f, 49, 55)
        z = -12 - 12*travel - 47*drop
        amplitude = ease(f, 0, 10) * (1-drop)
        span = 1.
    else:
        travel = ease(f, 106, 134)
        x = mix(LEFT.origin[0], DECK.origin[0], travel) + 187*leave + 65*ease(f, 190, 199)
        z = -12 - 12*travel + 19*leave
        amplitude = ease(f, 96, 106) * (1-.58*align) * (1-ease(f, 190, 198))
        span = (1-.71*align) * (1-ease(f, 188, 198))
    yaw = mix(LEFT.yaw, DECK.yaw, travel)
    sled = Mount((x, -4 - 2*align, z), mix(yaw, -15, align))
    fixes, beams, heights = [], [], []
    for i, target in enumerate(TARGET_LLR):
        t = (f - 140 - .35*i) / (22 - .35*i)
        repair = smootherstep(t)
        fixes.append(repair)
        beams.append(ease(f, 134+.8*i, 144+.8*i) * (1-ease(f, 164, 172)))
        # Leave the snap visibly in flight (~63% height) at the f154 lock.
        amount = dock(max(t, 0.)**1.05, .032, peak=.94) if i in ERRORS else repair
        value = STATIC_LLR[i] if noise else mix(WEAK_LLR[i], target, amount)
        heights.append(value * CONFIDENCE * amplitude)
    return Motion(
        f, noise, sled, span, amplitude, tuple(heights), tuple(fixes), tuple(beams),
        ease(f, 100, 106)*(1-ease(f, 140, 147)),
        ease(f, 34, 45)*(1-ease(f, 46, 56)),
        ease(f, 134, 145)*(1-ease(f, 164, 172)),
        ease(f, 46, 54)*(1-ease(f, 83, 95)),
        dock((f-47)/9, .035)*(1-ease(f, 83, 94)),
        ease(f, 177, 187)*(1-ease(f, 253, 269)),
        ease(f, 48, 58) if noise else ease(f, 180, 196),
        ease(f, 194, 207)*(1-ease(f, 253, 269)),
        tuple(dock((f-194-i*.65)/(14-i*.65))*(1-ease(f, 253, 269))
              for i in range(4)),
    )


def block_pose(i, t):
    # Chamfered modules slide up from the receiving slot.
    return BAY.at((i-1.5)*34 - 26*(1-t), -5 + 10*(1-t), -10 - 23*(1-t))


@dataclass(frozen=True)
class HudState:
    frame: int
    position: str
    narrative: str
    color: str
    badge: str
    callouts: tuple[str, ...]
    packet_xy: tuple[float, float]
    message_xy: tuple[float, float]


STATUS = (
    (46, "noise", "Pure noise burst glides into decoder — no valid codeword structure",
     "#fb7185", "H₀ GATE: CHECKING"),
    (96, "reject", "✕  Noise burst rejected by H₀ gate — 0 false accepts!",
     "#f43f5e", "✕ REJECTED  0 FA"),
    (134, "arrival", "Weak noisy real frame arrives — 2 soft LLR bars flipped by noise",
     "#38bdf8", "SOFT LLRs  2 ERR"),
    (174, "recover", "Soft-ML correlates all 8 analog LLRs — snapping 2 bad bars back",
     "#fbbf24", "SOFT-ML RECOVERY"),
    (200, "pass", "✓  Recovered candidate passes H₀ verification gate",
     "#34d399", "✓ H₀ PASS"),
    (270, "verified", "✓  Weak noisy frame recovered via soft-ML & verified — noise bursts rejected",
     "#34d399", "VERIFIED  0 FA"),
)
CALLOUTS = (("reject", 48, 84), ("errors", 104, 133), ("correlate", 136, 171),
            ("pass", 179, 204), ("message", 200, 258))


def get_hud_state(f):
    s = timeline(f)
    _, position, text, color, badge = next(row for row in STATUS if f < row[0])
    calls = tuple(name for name, a, b in CALLOUTS if a <= f <= b)
    # Center on the seam between the middle tiles, including their front depth.
    faces = [add(block_pose(i, t), mul(BAY.axes[1], -17*t))
             for i, t in enumerate(s.blocks) if i in (1, 2)]
    return HudState(f, position, text, color, badge, calls,
                    project(s.sled.origin), project(mul(add(*faces), .5)))


def srgb_to_linear(c: float) -> float:
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def hex_to_linear_rgba(hex_str: str, alpha: float = 1.0):
    h = hex_str.lstrip('#')
    r, g, b = (int(h[i:i+2], 16) / 255.0 for i in (0, 2, 4))
    return (srgb_to_linear(r), srgb_to_linear(g), srgb_to_linear(b), alpha)


# Explicit slot order is top, front, side, underside. Ramp palettes run dark to light.
TI = ("#24324a", "#1a2538", "#131c2c", "#0b1120")
EDGE = ("#475569", "#3b4c68", "#24324a", "#131c2c")
STEEL = ("#64748b", "#475569", "#334155", "#1a2538")
STATIC_GRAY = ("#cbd5e1", "#94a3b8", "#64748b", "#475569")
SKY = ("#7dd3fc", "#38bdf8", "#0284c7", "#0284c7")
BLUE = ("#60a5fa", "#2563eb", "#1d4ed8", "#60a5fa")
ROSE = ("#fda4af", "#f43f5e", "#be123c", "#fda4af")
GOLD = ("#fde047", "#fbbf24", "#d97706", "#b45309")
HOT = (SKY[0], "#fef08a", GOLD[2], GOLD[3])
GREEN = ("#86efac", "#22c55e", "#15803d", "#15803d")
WELL, DATUM = "#0b1120", "#94a3b8"
LIGHT = unit((-.45, -.62, .64))
STOPS = (0., .40, .65, .89)
# A more raking key separates the long crystal's crown and pavilion triangles.
GEM_LIGHT = unit((-.80, -.37, .56))
GEM_STOPS = (0., .49, .71, .83)


def tint(a, b, t):
    """Blend in display space and keep exact endpoint swatches."""
    if t <= 0:
        return a
    if t >= 1:
        return b
    return "#" + "".join(f"{round(mix(int(a[i:i+2],16), int(b[i:i+2],16), t)):02x}"
                         for i in (1, 3, 5))


def blend(a, b, t):
    return tuple(tint(x, y, t) for x, y in zip(a, b))


def palette(s):
    prism = ("#b45309", "#d97706", "#f59e0b", "#fbbf24")
    warm = ("#d97706", "#f59e0b", "#fbbf24", "#fde047")
    muted = ("#70432a", "#9d5d21", "#c47d21", "#de9d39")
    ring = ("#334155", "#475569", "#64748b", "#94a3b8")
    crimson = ("#881337", "#be123c", "#f43f5e", "#fda4af")
    emerald = ("#14532d", "#15803d", "#22c55e", "#86efac")
    pulse = ease(s.halo, 0, .16) * (1-ease(s.halo, .55, 1))
    colors = {
        "titanium": TI, "rim": EDGE, "steel": STEEL, "green": GREEN,
        "prism": blend(blend(prism, muted, s.muted), warm, s.lock),
        "housing": ("#131c2c", "#1a2538", "#24324a", "#3b4c68"),
        "status": blend(blend(ring, crimson, s.reject), emerald, s.passed),
        "halo": (tint(BG, ROSE[1] if s.noise else GREEN[1], pulse),),
        "led": (tint("#334155", GREEN[1], s.trim),),
        "glass": ("#0c4a6e",),
        "cross": ("#f8fafc", "#ffe4e6", "#fda4af", "#be123c"),
        "shutter": ("#be123c", "#881337", "#4c0519", "#4c0519"),
        "ghost": ("#24324a",),
    }
    idle_pad = tint("#24324a", "#5b2333", s.muted)
    for i, target in enumerate(TARGET_LLR):
        colors[f"pad{i}"] = (tint(idle_pad, GOLD[i%2], s.beams[i]),)
        if s.noise:
            swatch = ROSE if i in (0, 1, 3, 5, 7) else STATIC_GRAY
        elif i in ERRORS:
            t = s.repairs[i]
            swatch = blend(ROSE, GOLD, ease(t, 0, .52))
            # Cool the top facet first and keep the front luminous through the snap.
            swatch = blend(swatch, HOT, ease(t, .61, .82))
            swatch = blend(swatch, SKY, ease(t, .81, .96))
        else:
            swatch = SKY if target > 0 else BLUE
        colors[f"llr{i}"] = swatch
    return colors


@dataclass(frozen=True)
class Mesh:
    vertices: tuple
    faces: tuple


def extrude(outline, upright=False):
    """Counterclockwise plan or front outline, extruded to unit thickness."""
    n = len(outline)
    verts = tuple((x, -h, y) if upright else (x, y, h)
                  for h in (-.5, .5) for x, y in outline)
    faces = [tuple(reversed(range(n))), tuple(range(n, 2*n))]
    for i in range(n):
        j = (i+1) % n
        faces.append((i, j, j+n, i+n))
    return Mesh(verts, tuple(faces))


def clipped(c):
    d = .5 - c
    return ((-d, -.5), (d, -.5), (.5, -d), (.5, d),
            (d, .5), (-d, .5), (-.5, d), (-.5, -d))


def circle(n, position=0.):
    return tuple((cos(2*pi*i/n+position), sin(2*pi*i/n+position)) for i in range(n))


def bezel(n, profile):
    """Sweep a closed chamfer profile about local Y. Facets stay planar."""
    rim = circle(n, pi/n)
    vertices = tuple((r*x, y, r*z) for r, y in profile for x, z in rim)
    faces = []
    for k in range(len(profile)):
        a, b = k*n, ((k+1) % len(profile))*n
        for i in range(n):
            j = (i+1) % n
            faces.append((a+i, a+j, b+j, b+i))
    return Mesh(vertices, tuple(faces))


def crystal():
    # A narrow girdle between a checkerboard crown and eight pavilion facets.
    verts = [(0., 0., -22.)]
    for w, d, h, angle in ((49, 20, 1, pi/8), (49, 20, 4, pi/8), (26, 12, 14, 0)):
        verts.extend((w*x, d*y, h) for x, y in circle(8, angle))
    faces = [tuple(range(17, 25))]
    for i in range(8):
        j = (i+1) % 8
        faces.extend(((0, j+1, i+1), (i+1, j+1, j+9, i+9),
                      (i+9, j+9, j+17), (i+9, j+17, i+17)))
    return Mesh(tuple(verts), tuple(faces))


# Mesh templates can be inspected without importing mathutils or starting Blender.
MESHES = {
    "box": extrude(((-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5))),
    "step": extrude(clipped(.065)),
    "panel": extrude(clipped(.085), True),
    "stud": extrude(circle(8, pi/8), True),
    "prism": crystal(),
    "case": bezel(8, ((60, 11), (63, 7), (63, -6), (59, -11),
                      (50, -11), (47, -8), (47, 11))),
    "lens": bezel(16, ((50, 6), (50, -10), (48, -13), (42, -13),
                       (39, -10), (39, 6))),
    "halo": bezel(32, ((1, .5), (1, -.5), (.935, -.5), (.935, .5))),
    "plate": extrude(circle(8, pi/8), True),
    "cross": extrude(((0, -.26), (.71, -.97), (.97, -.71), (.26, 0),
                      (.97, .71), (.71, .97), (0, .26), (-.71, .97),
                      (-.97, .71), (-.26, 0), (-.97, -.71), (-.71, -.97)), True),
    "warning": extrude(((-.55, .45), (0., -.5), (.55, .45)), True),
    "diamond": extrude(((0, -.5), (.5, 0), (0, .5), (-.5, 0)), True),
    **dict.fromkeys((f"key{i}" for i in range(4)), extrude(clipped(.075), True)),
}
for quadrant in range(4):
    arc = circle(16)
    MESHES[f"iris{quadrant}"] = extrude(
        ((0., 0.),) + tuple(arc[(4*quadrant+j) % 16] for j in range(5)), True)


@dataclass(frozen=True)
class Part:
    name: str
    group: str
    shape: str
    material: str
    position: Vec
    size: Vec
    axes: tuple
    visible: bool = True

    def corners(self):
        for pt in MESHES[self.shape].vertices:
            v = tuple(p*s for p, s in zip(pt, self.size))
            yield add(self.position, rotate(self.axes, v))


class Assembly:
    def __init__(self, group, mount):
        self.group, self.mount = group, mount
        self.parts = []

    def place(self, name, at, size, mat, shape="box", visible=True, axes=None):
        self.parts.append(Part(self.group + " / " + name, self.group, shape, mat,
                               self.mount.at(*at), size, axes or self.mount.axes, visible))

    def rod(self, name, start, end, width, mat, visible=True):
        a, b = self.mount.at(*start), self.mount.at(*end)
        d = sub(b, a)
        if length(d) < .001:
            d, visible = Z, False
        w = unit(d)
        u = unit(cross(Y if abs(w[1]) < .98 else X, w))
        axes = (u, cross(w, u), w)
        self.place(name, mul(add(start, end), .5), (width, width, length(d)), mat,
                   visible=visible, axes=axes)

    def base(self, width, depth, top):
        self.place("foot", (0, 0, top-10), (width-13, depth-9, 7), "titanium", "step")
        self.place("reveal", (0, 0, top-7), (width-7, depth-4, 2), "rim", "step")
        self.place("plinth", (0, 0, top-3), (width, depth, 6), "titanium", "step")
        self.place("well", (0, 0, top+.15), (width-17, depth-12, .6), WELL, "step")
        for sign in (-1, 1):
            self.place(f"foot inset {sign}", (sign*(width/2-26), -depth/2-.25, top-3),
                       (19, .8, 2), "#3b4c68")


def channel():
    a = Assembly("Channel", LEFT)
    a.base(222, 76, -56)
    a.place("receiver back", (0, 29, -4), (212, 5, 107), "titanium", "panel")
    a.place("cyan back glazing", (0, 25, -4), (204, 1, 101), "glass", "panel")
    a.place("cyan canopy", (0, 2, 50), (211, 55, .8), "glass", "step")
    for sign in (-1, 1):
        a.place(f"stanchion {sign}", (105*sign, 21, -3), (7, 13, 111), "rim")
        a.place(f"cap {sign}", (105*sign, 1, 50), (7, 62, 6), "rim")
        a.place(f"socket {sign}", (103*sign, -3, -51), (10, 56, 10), "rim")
        a.place(f"index {sign}", (100*sign, -2, -12), (5, 3, 4), DATUM)
    for i, (y, z) in enumerate(((-27, 50), (27, 50), (-27, -54))):
        a.place(f"channel edge {i}", (0, y, z), (212, 5, 4), "rim")
    a.place("aperture", (0, -30, 51), (192, 1, 1.5), "#60a5fa")
    a.place("zero", (0, -2, -12), (202, 3, 2), DATUM)
    for i in range(25):
        a.place(f"scale {i}", ((i-12)*8, 19, 39), (1.3, 1, 6 if i%4 == 0 else 3),
                "#3b4c68")
    for i, h in enumerate(WEAK_LLR):
        a.place(f"preview {i}", ((i-3.5)*BAR_PITCH, 13, -12+16*h),
                (9, 4, 32*abs(h)), "ghost")
    def carrier(i):
        return -98+196*i/40, 9, -12+21*sin(5*pi*i/40)
    for i in range(40):
        a.rod(f"carrier {i}", carrier(i), carrier(i+1), 3.1,
              "#0c4a6e" if (i//8)%2 == 0 else "#1e3a5f")
    return a.parts


def track():
    a = Assembly("Track", Mount((0, 0, 0)))
    # Keep the rails below the negative caps and clear of the gate aperture.
    for sign in (-1, 1):
        for i, (lo, hi, z) in enumerate(((-234, -110, -61), (-110, 84, -72),
                                        (150, 224, -61))):
            x = (lo+hi)/2
            a.place(f"beam {sign}.{i}", (x, sign*17, z), (hi-lo, 7, 8), "rim")
            a.place(f"fiber {sign}.{i}", (x, sign*17, z+4.4), (hi-lo, 3, 1.2), "#64748b")
        for i, x in enumerate((-148, -115, 179)):
            a.place(f"coupler {sign}.{i}", (x, sign*17, -61), (6, 10, 11), "steel")
    return a.parts


def decoder():
    a = Assembly("Decoder", DECK)
    a.base(194, 54, -75)
    a.place("drop chute", (13, -6, -74), (147, 31, 1), WELL, "step")
    for sign in (-1, 1):
        # A pair of articulated rear braces leaves the entire signal path open.
        heel = (sign*80, 20, -65)
        elbow = (sign*75+7, 35, 10)
        grip = (sign*44+10, 42, 35)
        a.rod(f"strut {sign}", heel, elbow, 11, "rim")
        a.rod(f"yoke {sign}", elbow, grip, 12, "rim")
        a.rod(f"strut inlay {sign}", add(heel, (0, -6, 0)), add(elbow, (0, -6, 0)),
              2.2, "#64748b")
        a.place(f"saddle {sign}", (sign*79, 15, -63), (21, 19, 13), "steel", "step")
        a.place(f"pivot {sign}", elbow, (10, 16, 10), "titanium", "stud")
        a.place(f"bearing {sign}", add(elbow, (0, -9, 0)), (5, 3, 5), "steel", "stud")
        a.place(f"claw {sign}", grip, (15, 19, 15), "steel", "step")
        a.place(f"clamp {sign}", add(grip, (0, -10, 0)), (8, 2, 4), GOLD[2])
    # Bring the row to the front edge so negative LLRs don't cover lit pads.
    a.place("comb", (0, -11, -71), (165, 25, 8), "rim", "step")
    for i in range(8):
        x = (i-3.5)*BAR_PITCH
        a.place(f"seat {i}", (x, -13, -67), (14, 20, 3), "titanium", "step")
        a.place(f"contact {i}", (x, -15, -65), (9, 8, 1.3), f"pad{i}")
    a.place("crystal mount", (9, 50, 37), (98, 9, 8), "rim", "step")
    jewel = Assembly("Prism", PRISM)
    jewel.place("soft ML", (0, 0, 0), (1, 1, 1), "prism", "prism")
    return a.parts + jewel.parts


def portal():
    a = Assembly("Gate", GATE)
    a.place("octagonal housing", (0, 0, 0), (1, 1, 1), "housing", "case")
    a.place("verifier", (0, 0, 0), (1, 1, 1), "status", "lens")
    for i, (x, z) in enumerate(circle(8)):
        a.place(f"bolt {i}", (54*x, -11.4, 54*z), (2.2, 1.4, 2.2), "steel", "stud")
    base = Assembly("Gate", Mount((117., 0., 0.), 12))
    base.base(85, 58, -70)
    base.place("hinge", (0, 9, -66), (42, 14, 14), "rim", "step")
    return a.parts + base.parts


def receiver():
    a = Assembly("Output", BAY)
    a.base(180, 69, -58)
    a.place("cabinet", (0, 26, -6), (176, 17, 111), "titanium", "panel")
    a.place("socket", (0, 16, -8), (163, 3, 96), WELL, "panel")
    for i in range(4):
        for sign in (-1, 1):
            a.place(f"guide {sign}.{i}", ((i-1.5)*34, 13, -10+sign*33),
                    (18, 1.5, 2), "#1e293b")
    for sign in (-1, 1):
        a.place(f"jamb {sign}", (82*sign, -2, -6), (14, 54, 106), "titanium", "step")
        a.place(f"inner edge {sign}", (76*sign, -29, -7), (2.5, 3, 98), "led")
        a.place(f"cap {sign}", (82*sign, -5, 44), (15, 52, 7), "rim", "step")
        for z in (-49, 33):
            a.place(f"rivet {sign}.{z}", (84*sign, -29, z), (2, 2, 2), "steel", "stud")
    a.place("lintel", (0, 2, 44), (176, 57, 9), "titanium", "step")
    a.place("crown", (0, 4, 49), (144, 34, 2), "rim", "step")
    for i, z in enumerate((-55, 41)):
        a.place(f"horizontal LED {i}", (0, -29, z), (154, 3, 2.5), "led")
    return a.parts


@lru_cache(maxsize=1)
def hardware():
    return tuple(channel() + track() + decoder() + portal() + receiver())


def packet(s):
    a = Assembly("Packet", s.sled)
    fan = Assembly("Correlation", Mount((0, 0, 0)))
    spacing, amp = s.span, s.amplitude
    shown = min(spacing, amp) > .005
    a.place("sled", (0, 0, 0), (151*spacing, 15*amp, 5*amp), "rim", "step", shown)
    a.place("reference", (0, -7.7*amp, 0), (149*spacing, amp, 2*amp), DATUM, visible=shown)
    a.place("lock", (0, -8.5, 0), (152*s.lock, 1, 3), GOLD[1], visible=s.lock > .001)
    apex = PRISM.at(0, 0, -22)
    # Aim within each cap to keep adjacent rays separated in the pinhole view.
    offsets = (0, 4, -1, 3, 0, 0, -4, 0)
    for i, h in enumerate(s.heights):
        x = (i-3.5)*BAR_PITCH*spacing
        a.place(f"LLR {i}", (x, 0, h/2), (10.8*spacing, 11*min(amp, spacing), abs(h)), f"llr{i}",
                visible=shown and abs(h) > .02)
        # Land at the exposed upper end, including the datum end for negative LLRs.
        tip = ease(h, 2.5, 8)
        contact = s.sled.at(x + offsets[i], mix(-8.5, -5.5, tip), mix(1., h, tip))
        if i in ERRORS:
            w = s.warnings
            a.place(f"fault {i}", (x, -5, 11), (10*w, 4*w, 10*w),
                    ROSE[1], "warning", w > .001)
            t = s.repairs[i]
            k = s.beams[i] * ease(t, .15, .30) * (1-ease(t, .80, .92))
            contact = add(contact, (0, 0, 3.6*k))
            fan.place(f"lock node {i}", contact, (12*k, 3*k, 12*k),
                      GOLD[0], "diamond", k > 0)
            fan.place(f"glint {i}", add(contact, (0, -1.6*k, 0)), (6*k, k, 6*k),
                      "#fef9c3", "diamond", k > 0)
        end = add(apex, mul(sub(contact, apex), s.beams[i]))
        fan.rod(f"ray {i}", apex, end, 1.65, GOLD[i%2], s.beams[i] > .001)
    return a.parts + fan.parts


def moving_parts(s):
    gate = Assembly("Gate", GATE)
    k = s.shutter
    for i, (x, z) in enumerate(circle(4, pi/4)):
        gate.place(f"iris {i}", (45*x*(1-k), -2, 45*z*(1-k)),
                   (41*k, 5*k, 41*k), "shutter", f"iris{i}", k > .001)
    gate.place("barrier", (0, -6, 0), (40*k, 3*k, 40*k), "shutter", "plate", k > .001)
    gate.place("rejection", (0, -10, 0), (22*k, 6*k, 22*k), "cross", "cross", k > .001)
    r = 58 + 7*s.halo
    gate.place("echo", (0, -14, 3), (r, 1, r), "halo", "halo", 0 < s.halo < 1)
    output = Assembly("Output", Mount((0, 0, 0)))
    for i, t in enumerate(s.blocks):
        output.place(f"message {i}", block_pose(i, t), (30*t, 34*t, 56*t),
                     "green", f"key{i}", t > .001, BAY.axes)
    return tuple(packet(s) + gate.parts + output.parts)


def projected_bounds(parts, width=WIDTH, height=HEIGHT):
    """Exact extrema over all visible mesh corners, including chamfers."""
    xs, ys = zip(*(project_world_to_pixel(*world(p), width, height)
                   for part in parts if part.visible for p in part.corners()))
    return min(xs), min(ys), max(xs), max(ys)


def station_bounds():
    return {group: projected_bounds(p for p in hardware() if p.group == group)
            for group in ("Channel", "Decoder", "Prism", "Gate", "Output", "Track")}


GATE_TOP_Y = projected_bounds(p for p in hardware() if p.group == "Gate")[1]
PRISM_TOP_Y = projected_bounds(p for p in hardware() if p.group == "Prism")[1]


def check_layout(frames=range(TOTAL_FRAMES), width=WIDTH, height=HEIGHT):
    """Preflight without bpy. Bounds are scaled for proportional output sizes."""
    fixed = projected_bounds(hardware(), width, height)
    bay_start = station_bounds()["Output"][0]
    bounds = [fixed]
    for f in frames:
        parts = moving_parts(timeline(f))
        if any(p.visible for p in parts):
            bounds.append(projected_bounds(parts, width, height))
        packet_parts = [p for p in parts if p.group == "Packet" and p.visible]
        if f < 194 and packet_parts and projected_bounds(packet_parts)[2] >= bay_start:
            raise ValueError(f"Packet intrudes into the empty bay at {f}")
    l, t, r, b = zip(*bounds)
    result = min(l), min(t), max(r), max(b)
    if (min(l) < 20*width/WIDTH or max(r) > 820*width/WIDTH or
            min(t) < 58*height/HEIGHT or max(b) > 236*height/HEIGHT):
        raise ValueError(f"Hardware outside safe area at {width}x{height}: {result}")
    return result


# Blender adapter. The Python drawing above also serves as the preflight model.
def emission_material(name, colors):
    """Return one material and the exact sockets/stops to recolor per frame."""
    mat = bpy.data.materials.new("Bobcat / " + name)
    if mat.node_tree is None:
        mat.use_nodes = True
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    nodes.clear()
    out = nodes.new("ShaderNodeOutputMaterial")
    emit = nodes.new("ShaderNodeEmission")
    emit.inputs["Strength"].default_value = 1.
    shader = emit.outputs[0]
    if name == "glass":
        transparent = nodes.new("ShaderNodeBsdfTransparent")
        transparent.inputs[0].default_value = hex_to_linear_rgba("#ffffff")
        mixer = nodes.new("ShaderNodeMixShader")
        mixer.inputs[0].default_value = .16
        links.new(transparent.outputs[0], mixer.inputs[1])
        links.new(shader, mixer.inputs[2])
        shader = mixer.outputs[0]
    links.new(shader, out.inputs["Surface"])
    if len(colors) == 1:
        socket = emit.inputs["Color"]
        socket.default_value = hex_to_linear_rgba(colors[0])
        return mat, [(socket, "default_value")]

    geometry = nodes.new("ShaderNodeNewGeometry")
    product = nodes.new("ShaderNodeVectorMath")
    product.operation = "DOT_PRODUCT"
    product.inputs[1].default_value = GEM_LIGHT if name == "prism" else LIGHT
    links.new(geometry.outputs["True Normal"], product.inputs[0])
    mapping = nodes.new("ShaderNodeMapRange")
    for key, value in (("From Min", -1.), ("From Max", 1.), ("To Min", 0.), ("To Max", 1.)):
        mapping.inputs[key].default_value = value
    links.new(product.outputs["Value"], mapping.inputs["Value"])
    ramp = nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.interpolation = "CONSTANT"
    stops = ramp.color_ramp.elements
    levels = GEM_STOPS if name == "prism" else STOPS
    stops[1].position = levels[-1]
    for pos in levels[1:-1]:
        stops.new(pos)
    for stop, color in zip(stops, colors):
        stop.color = hex_to_linear_rgba(color)
    links.new(mapping.outputs["Result"], ramp.inputs["Fac"])
    links.new(ramp.outputs["Color"], emit.inputs["Color"])
    return mat, [(stop, "color") for stop in stops]


def configure_scene(samples, width, height):
    scene = bpy.data.scenes.new("Bobcat")
    if bpy.context.window:
        bpy.context.window.scene = scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "GPU"
    prefs = bpy.context.preferences.addons["cycles"].preferences
    prefs.compute_device_type = "OPTIX"
    prefs.get_devices()
    for device in prefs.devices:
        device.use = device.type == "OPTIX"
    if not any(d.use and d.type == "OPTIX" for d in prefs.devices):
        raise RuntimeError("No OptiX device detected. Check the GPU and driver on the render host.")
    c = scene.cycles
    c.samples = samples
    c.use_adaptive_sampling = False
    c.use_denoising = False
    c.use_animated_seed = False
    c.seed = 0
    c.max_bounces = 0
    c.diffuse_bounces = 0
    c.glossy_bounces = 0
    c.transmission_bounces = 0
    c.volume_bounces = 0
    c.transparent_max_bounces = 8
    if hasattr(c, "transparent_min_bounces"):
        c.transparent_min_bounces = 8
    c.caustics_reflective = False
    c.caustics_refractive = False
    c.pixel_filter_type = "BLACKMAN_HARRIS"
    if hasattr(c, "filter_width"):
        c.filter_width = 1.15
    else:
        scene.render.filter_size = 1.15
    view = scene.view_settings
    view.view_transform = "Standard"
    view.look = "None"
    view.exposure = 0.
    view.gamma = 1.
    r = scene.render
    r.resolution_percentage = 100
    r.resolution_x, r.resolution_y = width, height
    r.pixel_aspect_x = r.pixel_aspect_y = 1.
    r.fps, r.fps_base = FPS, 1.
    r.dither_intensity = 0.
    r.film_transparent = False
    r.use_motion_blur = False
    r.use_persistent_data = True
    r.image_settings.file_format = "PNG"
    r.image_settings.color_mode = "RGB"
    r.image_settings.color_depth = "8"
    r.image_settings.compression = 15

    sky = bpy.data.worlds.new("Navy")
    scene.world = sky
    if sky.node_tree is None:
        sky.use_nodes = True
    nodes = sky.node_tree.nodes
    nodes.clear()
    bg = nodes.new("ShaderNodeBackground")
    bg.inputs["Color"].default_value = hex_to_linear_rgba(BG)
    bg.inputs["Strength"].default_value = 1.
    out = nodes.new("ShaderNodeOutputWorld")
    sky.node_tree.links.new(bg.outputs[0], out.inputs["Surface"])

    lens = bpy.data.cameras.new("Architectural")
    lens.type, lens.lens = "PERSP", LENS
    lens.sensor_width, lens.sensor_fit = SENSOR_WIDTH, "HORIZONTAL"
    cam = bpy.data.objects.new("Locked camera", lens)
    scene.collection.objects.link(cam)
    scene.camera = cam
    cam.location = CAMERA
    cam.rotation_euler = Matrix((RIGHT, UP, mul(FORWARD, -1))).transposed().to_euler()
    return scene


RAMPS = {"prism", "housing", "status"}


class Renderer:
    def __init__(self, scene):
        self.scene = scene
        self.materials, self.bindings, self.objects = {}, {}, {}
        self.colors = palette(timeline(0))
        for p in hardware() + moving_parts(timeline(0)):
            self.build(p)

    def slots(self, name):
        if name not in self.materials:
            colors = self.colors.get(name, (name,))
            groups = [colors] if name in RAMPS else [(c,) for c in colors]
            mats, targets = [], []
            for group in groups:
                mat, sockets = emission_material(name, group)
                mats.append(mat)
                targets.extend(sockets)
            self.materials[name] = mats
            self.bindings[name] = targets
        return self.materials[name]

    def build(self, p):
        template = MESHES[p.shape]
        mesh = bpy.data.meshes.new(p.name)
        mesh.from_pydata(template.vertices, [], template.faces)
        mesh.update()
        slots = self.slots(p.material)
        for mat in slots:
            mesh.materials.append(mat)
        for poly in mesh.polygons:
            poly.use_smooth = False
            if len(slots) == 4:
                nx, ny, nz = poly.normal
                if nz > .5:
                    poly.material_index = 0
                elif nz < -.5:
                    poly.material_index = 3
                elif ny < -.5:
                    poly.material_index = 1
                else:
                    poly.material_index = 2
        obj = bpy.data.objects.new(p.name, mesh)
        self.scene.collection.objects.link(obj)
        self.objects[p.name] = obj
        self.apply(p)

    def apply(self, p):
        obj = self.objects[p.name]
        obj.hide_render = not p.visible
        if p.visible:
            obj.location = world(p.position)
            obj.rotation_euler = Matrix([rotate((RIGHT, BACK, Z), v)
                                         for v in p.axes]).transposed().to_euler()
            obj.scale = mul(p.size, 1/UNIT)

    def update_scene(self, frame):
        state = timeline(frame)
        for part in moving_parts(state):
            self.apply(part)
        colors = palette(state)
        for name, swatches in colors.items():
            if swatches != self.colors[name]:
                for (target, attr), color in zip(self.bindings[name], swatches):
                    setattr(target, attr, hex_to_linear_rgba(color))
        self.colors = colors
        if bpy.context.scene == self.scene:
            bpy.context.view_layer.update()
        else:
            self.scene.view_layers[0].update()


def parse_frames(value):
    try:
        frames = list(dict.fromkeys(int(i) for i in value.split(",")))
    except ValueError as exc:
        raise argparse.ArgumentTypeError("Expected comma-separated frame numbers") from exc
    if not all(0 <= f < TOTAL_FRAMES for f in frames):
        raise argparse.ArgumentTypeError(f"Frames must be in 0..{TOTAL_FRAMES-1}")
    return frames


def main(argv=None):
    parser = argparse.ArgumentParser(description="Render Bobcat PNGs with Blender OptiX")
    parser.add_argument("--output-dir", type=Path, default=Path("/tmp/wh3_blender/bobcat/frames_raw"))
    parser.add_argument("--start-frame", type=int, default=0)
    parser.add_argument("--end-frame", type=int, default=TOTAL_FRAMES-1)
    parser.add_argument("--frames", type=parse_frames)
    parser.add_argument("--samples", type=int, default=24)
    parser.add_argument("--width", type=int, default=WIDTH)
    parser.add_argument("--height", type=int, default=HEIGHT)
    if argv is None:
        if "--" in sys.argv:
            argv = sys.argv[sys.argv.index("--")+1:]
        elif Path(sys.argv[0]).stem.lower().startswith("blender"):
            argv = []  # No script arguments after Blender's own switches.
        else:
            argv = sys.argv[1:]
    args = parser.parse_args(argv)
    if args.frames is None and not 0 <= args.start_frame <= args.end_frame < TOTAL_FRAMES:
        parser.error("Expected 0 <= start-frame <= end-frame <= 269")
    if min(args.samples, args.width, args.height) < 1:
        parser.error("Samples and dimensions must be positive")
    frames = args.frames or range(args.start_frame, args.end_frame + 1)
    if bpy is None:
        parser.error("Run this renderer from Blender with an OptiX GPU")
    print("Projected hardware bounds", check_layout(frames, args.width, args.height))
    args.output_dir.mkdir(parents=True, exist_ok=True)
    scene = configure_scene(args.samples, args.width, args.height)
    renderer = Renderer(scene)
    for f in frames:
        renderer.update_scene(f)
        scene.render.filepath = str(args.output_dir.resolve() / f"frame_{f:04d}.png")
        result = bpy.ops.render.render(write_still=True, scene=scene.name)
        if "FINISHED" not in result:
            raise RuntimeError(f"Render failed at {f}: {result}")


if __name__ == "__main__":
    main()
