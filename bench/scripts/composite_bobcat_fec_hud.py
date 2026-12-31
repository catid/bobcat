"""Composite Bobcat Bit-FEC HUD typography over the matching Blender PNG sequence.

python3 composite_bobcat_fec_hud.py --input-dir frames_raw --output-dir frames
"""
from __future__ import annotations

import argparse
from functools import lru_cache
from pathlib import Path
import re

from PIL import Image, ImageDraw, ImageFont

from render_bobcat_fec_blender import (
    WIDTH, HEIGHT, LEFT_X, CENTER_X, RIGHT_X, PRISM_X, PRISM_TOP_Y,
    GATE_X, GATE_TOP_Y, OUTPUT_CENTER_Y, TOTAL_FRAMES, HudState,
    get_hud_state, parse_frames,
)

SS = 2
FONT_DIR = Path("/usr/share/fonts/truetype/dejavu")
BOLD = "DejaVuSans-Bold.ttf"
SANS = "DejaVuSans.ttf"
MONO = "DejaVuSansMono-Bold.ttf"
WHITE, SLATE = "#f8fafc", "#94a3b8"
RED = ("#4c0519", "#f43f5e", "#fda4af")
AMBER = ("#451a03", "#fbbf24", "#fde047")
EMERALD = ("#052e16", "#22c55e", "#86efac")
IDLE = ("#162033", "#334155", SLATE)
THEMES = {
    "noise": ("#1a2538", "#64748b", "#fbbf24"),
    "reject": RED, "arrival": RED, "recover": AMBER, "pass": EMERALD,
    "verified": EMERALD,
}

TITLE = "Bobcat Arbitrary-(n, k) Bit-FEC"
SUBTITLE = "Encode any k message bits into n channel bits (1 ≤ k ≤ n ≤ 65,536)"
LEGEND = (
    ("#38bdf8", "k Data"),
    ("#a78bfa", "n−k Parity"),
    ("#f43f5e", "Noise / Reject"),
    ("#fbbf24", "List Search"),
    ("#22c55e", "Verified"),
)


@lru_cache(maxsize=None)
def font(face, size):
    return ImageFont.truetype(str(FONT_DIR / face), round(size * SS))


MARKS = {
    "✕": ((0, 3), (3, 0), (8, 5), (13, 0), (16, 3), (11, 8),
          (16, 13), (13, 16), (8, 11), (3, 16), (0, 13), (5, 8)),
    "✓": ((0, 8), (3, 5), (6, 9), (13, 1), (16, 4), (6, 15)),
}


@lru_cache(maxsize=128)
def layout(text, face, size, tracking=0):
    base = font(face, size)
    pen = 0.
    runs, boxes = [], []
    for token in re.split(r"([✕✓])", text):
        if not token:
            continue
        for part in token if tracking else (token,):
            if runs:
                pen += tracking
            x = round(pen)
            if part in MARKS:
                side = round(.88 * size * SS)
                y = round((base.getbbox("H", anchor="ls")[1] - side) / 2)
                points = tuple((x + round(u*(side-1)/16), y + round(v*(side-1)/16))
                               for u, v in MARKS[part])
                runs.append((points, None, part))
                boxes.append((x, y, x+side, y+side))
                pen += side
            else:
                l, t, r, b = base.getbbox(part, anchor="ls")
                runs.append(((x, 0), base, part))
                boxes.append((x+l, t, x+r, b))
                pen += base.getlength(part)
    left, top, right, bottom = zip(*(boxes or [(0, 0, 0, 0)]))
    return tuple(runs), (min(left), min(top), max(right), max(bottom))


def width(text, face, size):
    _, (left, _, right, _) = layout(text, face, size)
    return (right-left) / SS


def xy(x, y):
    return round(x*SS), round(y*SS)


def label(draw, x, y, text, color, size, face=BOLD, align="center", *,
          tracking=0, baseline=False):
    runs, (left, top, right, bottom) = layout(text, face, size, tracking)
    px, py = xy(x, y)
    offsets = {"left": left, "center": (left+right)/2, "right": right}
    px = round(px-offsets[align])
    if not baseline:
        py = round(py-(top+bottom)/2)
    for pos, f, part in runs:
        if f is None:
            draw.polygon([(px+u, py+v) for u, v in pos], fill=color)
        else:
            draw.text((px+pos[0], py+pos[1]), part, color, font=f, anchor="ls")


def rounded(draw, box, radius, fill, border=None):
    x1, y1, x2, y2 = box
    draw.rounded_rectangle((xy(x1, y1), xy(x2-1/SS, y2-1/SS)),
                           round(SS*radius), fill, border, SS)


def pill(draw, x, y, text, theme, size=9, face=BOLD, h=17, pad=8):
    fill, edge, ink = theme
    half = width(text, face, size)/2 + pad
    rounded(draw, (x-half, y-h/2, x+half, y+h/2), h/2, fill, edge)
    label(draw, x, y, text, ink, size, face)


def station_label(draw, x, text):
    label(draw, x, 50, text, SLATE, 9.5, tracking=1, baseline=True)


def check_header_layout():
    title_right = 16 + max(width(TITLE, BOLD, 15), width(SUBTITLE, SANS, 9.5))
    end = 824
    for _, text in reversed(LEGEND):
        end -= width(text, SANS, 9.5) + 5 + 8 + 14
    legend_left = end + 14
    gap = legend_left - title_right
    if gap < 14:
        raise ValueError(f"Header title/subtitle too close to legend: gap={gap:.1f} px")
    return gap


@lru_cache(maxsize=1)
def header():
    check_header_layout()
    layer = Image.new("RGBA", (WIDTH*SS, HEIGHT*SS))
    draw = ImageDraw.Draw(layer)
    rounded(draw, (0, 0, WIDTH, HEIGHT), 10, None, "#243452")
    label(draw, 16, 13, TITLE, WHITE, 15, align="left")
    label(draw, 16, 29, SUBTITLE, SLATE, 9.5, SANS, "left")
    end = 824
    for color, text in reversed(LEGEND):
        label(draw, end, 18, text, "#cbd5e1", 9.5, SANS, "right")
        end -= width(text, SANS, 9.5) + 5
        rounded(draw, (end-8, 14, end, 22), 2, color)
        end -= 14
    station_label(draw, LEFT_X, "CHANNEL (n Q4 LLRs)")
    station_label(draw, CENTER_X, "BOBCAT SEARCH + VERIFY")
    station_label(draw, RIGHT_X, "VERIFIED (k BITS)")
    return layer


def status_metrics(state):
    narrative = width(state.narrative, BOLD, 10.5)
    badge = width(state.badge, MONO, 9.5) + 18
    return narrative, badge, (820-badge) - (26+narrative)


def status_bar(draw, state):
    _, badge_width, gap = status_metrics(state)
    if gap < 12:
        raise ValueError(f"Frame {state.frame}: status gap is only {gap:g} px")
    theme = THEMES[state.position]
    rounded(draw, (14, 242, 826, 268), 6, "#162033", theme[1])
    label(draw, 26, 255, state.narrative, state.color, 10.5, align="left")
    pill(draw, 820-badge_width/2, 255, state.badge, theme, 9.5, MONO, h=18, pad=9)


def callouts(draw, state):
    for name in state.callouts:
        if name == "reject":
            pill(draw, GATE_X, GATE_TOP_Y-19, "✕ VERIFY REJECT", RED, 9.0)
            pill(draw, RIGHT_X, OUTPUT_CENTER_Y, "MSG_OUT UNTOUCHED", IDLE, 9.0, MONO, 19)
        elif name == "errors":
            rail_x = max(205, min(240, state.packet_xy[0]))
            pill(draw, rail_x, 230, "2 CORRUPTED Q4 LLRs", RED)
        elif name == "correlate":
            pill(draw, PRISM_X, PRISM_TOP_Y-15, "TRELLIS LIST SEARCH", AMBER, h=15)
        elif name == "pass":
            pill(draw, GATE_X, GATE_TOP_Y-19, "✓ VERIFY_CB OK", EMERALD, 9.0)
        elif name == "message":
            pill(draw, *state.message_xy, "k-BIT MSG OK", ("#052e16", "#86efac", WHITE),
                 11.0, h=21, pad=10)


def composite(raw: Image.Image, state: HudState) -> Image.Image:
    layer = header().copy()
    draw = ImageDraw.Draw(layer)
    status_bar(draw, state)
    callouts(draw, state)
    w, h = raw.size
    scaled_h = round(HEIGHT*w / WIDTH)
    if h < scaled_h:
        raise ValueError("The HUD needs at least the 840 × 276 design aspect height")
    if scaled_h != h:
        centered = Image.new("RGBA", (SS*WIDTH, round(SS*WIDTH*h/w)))
        centered.paste(layer, (0, (centered.height-layer.height)//2))
        layer = centered
    overlay = layer.resize(raw.size, Image.Resampling.LANCZOS)
    return Image.alpha_composite(raw.convert("RGBA"), overlay).convert("RGB")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input-dir", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--frames", type=parse_frames)
    args = parser.parse_args(argv)
    if not args.input_dir.is_dir():
        parser.error(f"No input directory at {args.input_dir}")
    if args.input_dir.resolve() == args.output_dir.resolve():
        parser.error("Keep the raw and composited sequences in separate directories")
    frames = args.frames
    if frames is None:
        frames = sorted(int(p.stem[6:]) for p in args.input_dir.iterdir()
                        if p.is_file() and re.fullmatch(r"frame_[0-9]{4}\.png", p.name))
    if not frames:
        parser.error("No frame_NNNN.png inputs found")
    for f in frames:
        if f >= TOTAL_FRAMES:
            parser.error(f"Frame {f} outside 0..{TOTAL_FRAMES-1}")
        if not (args.input_dir / f"frame_{f:04d}.png").is_file():
            parser.error(f"Missing frame_{f:04d}.png")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for f in frames:
        name = f"frame_{f:04d}.png"
        with Image.open(args.input_dir / name) as raw:
            frame = composite(raw, get_hud_state(f))
        frame.save(args.output_dir / name, compress_level=3)
    print(f"Composited {len(frames)} frames in {args.output_dir}")


if __name__ == "__main__":
    main()
