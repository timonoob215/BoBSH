#!/usr/bin/env python3
# make-cursor.py - draws the "BoB" mouse cursor theme for Linux Mint.
#
#   python3 make-cursor.py             make the theme in ./BoB (next to this file)
#   python3 make-cursor.py --install   ...and copy it to ~/.icons/BoB (only for you, no sudo)
#   python3 make-cursor.py --preview   also save preview.png (all cursors side by side)
#
# Then pick it: Menu > Themes > Mouse Pointer > BoB   (or run:
#   gsettings set org.cinnamon.desktop.interface cursor-theme BoB )
#
# How it works (only Python, no extra programs):
#   - Every cursor is drawn from simple shapes (an arrow, circles, rounded boxes,
#     thick lines) on a 32 x 32 "paper". Each shape knows, for any point, how far
#     away its edge is ("distance field"). Inside and far from the edge = BoB green,
#     near the edge = black outline, outside = see-through. That gives BoB's black
#     outline around everything for free, at any size.
#   - Pixels near an edge are checked at 6 x 6 spots and averaged, so edges are
#     smooth. (Pixels far from every edge are checked once: much faster.)
#   - Every cursor is made in 8 sizes, 24 to 128 pixels, for normal and sharp
#     screens and for the "big cursor" setting.
#   - The pictures are written in the "Xcursor" file format that Linux uses for cursors.
#   - BoB's face is his real one: it's read from face.h (the same pixel art the
#     `bob` command shows), so if you redraw BoB, run this again and the
#     cursors change too. Only some cursors have him: waiting (happy BoB with a
#     spinning ring) and "not allowed" (sad BoB). The rest are plain BoB green.
#   - Rounded and smooth, in the style of Bibata Modern. Any cursor we don't draw
#     comes from Bibata Modern (Mint has it), or else Adwaita.
import math
import os
import shutil
import struct
import sys
import zlib

SIZES = [24, 32, 40, 48, 64, 72, 96, 128]   # small for normal screens, big for sharp ones
SAMPLES = 6                       # 6 x 6 checks per pixel near edges (smooth edges)
GREEN = (60, 200, 70)             # BoB green
LIGHT = (130, 235, 130)           # a lighter green for a little shine
BLACK = (15, 15, 15)
RED = (220, 50, 50)
WHITE = (250, 250, 250)
LINE = 1.15                       # outline thickness (in 32-paper units), thin like Bibata


# ---------- shapes: each one = a function "how far is the edge?" ----------
# (negative = inside the shape, positive = outside)
def polygon(points):
    def dist(x, y):
        inside, best = False, 1e9
        n = len(points)
        for i in range(n):
            ax, ay = points[i]
            bx, by = points[(i + 1) % n]
            # crossing test: is the point inside?
            if (ay > y) != (by > y) and x < (bx - ax) * (y - ay) / (by - ay) + ax:
                inside = not inside
            # distance to this edge
            dx, dy = bx - ax, by - ay
            t = max(0, min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
            best = min(best, math.hypot(x - ax - t * dx, y - ay - t * dy))
        return -best if inside else best
    return dist


def circle(cx, cy, r):
    return lambda x, y: math.hypot(x - cx, y - cy) - r


def ring(cx, cy, r, thick):
    return lambda x, y: abs(math.hypot(x - cx, y - cy) - r) - thick / 2


def box(x0, y0, x1, y1, round_=0.0):
    cx, cy, hx, hy = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2 - round_, (y1 - y0) / 2 - round_
    def dist(x, y):
        qx, qy = abs(x - cx) - hx, abs(y - cy) - hy
        return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - round_
    return dist


def line(ax, ay, bx, by, r):
    """a thick line with round ends"""
    def dist(x, y):
        dx, dy = bx - ax, by - ay
        t = max(0, min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy or 1)))
        return math.hypot(x - ax - t * dx, y - ay - t * dy) - r
    return dist


def rounded(shape, r):
    """the same shape with rounded corners (it also gets r bigger all around)"""
    return lambda x, y: shape(x, y) - r


def arc(cx, cy, r, thick, start, span):
    """a piece of a ring (angles in turns: 0..1), with round ends - the spinner"""
    a0 = start * 2 * math.pi
    a1 = (start + span) * 2 * math.pi
    ends = [(cx + r * math.cos(a), cy + r * math.sin(a)) for a in (a0, a1)]
    def dist(x, y):
        ang = (math.atan2(y - cy, x - cx) - a0) % (2 * math.pi)
        if ang <= a1 - a0:
            return abs(math.hypot(x - cx, y - cy) - r) - thick / 2
        return min(math.hypot(x - ex, y - ey) for ex, ey in ends) - thick / 2
    return dist


def turned(shape, degrees, cx=16, cy=16):
    """the same shape, turned around cx,cy (clockwise on screen)"""
    a = math.radians(degrees)
    c, s_ = math.cos(a), math.sin(a)
    return lambda x, y: shape(cx + (x - cx) * c + (y - cy) * s_, cy - (x - cx) * s_ + (y - cy) * c)


def union(*shapes):
    return lambda x, y: min(s(x, y) for s in shapes)


def moved(shape, dx, dy):
    return lambda x, y: shape(x - dx, y - dy)


# A drawing = a list of layers, painted in order: (shape, colour, outlined?)
# outlined: the shape gets BoB's black outline (the colour is used inside it).
def paint(layers, size):
    """-> list of rows of (r, g, b, alpha), size x size pixels"""
    scale = 32.0 / size
    reach = 0.75 * scale + LINE                    # how close an edge must be to need care
    rows = []
    for py in range(size):
        row = []
        for px in range(size):
            # quick look at the middle of the pixel: is any edge (or BoB's face,
            # which has lots of little pixels) near? If not, one check is enough.
            cx, cy = (px + 0.5) * scale, (py + 0.5) * scale
            n_side = 1
            for shape, col, outlined in layers:
                d = shape(cx, cy)
                if abs(d) < reach or (callable(col) and d < reach):
                    n_side = SAMPLES
                    break
            acc = [0.0, 0.0, 0.0, 0.0]
            for sy in range(n_side):
                for sx in range(n_side):
                    x = (px + (sx + 0.5) / n_side) * scale
                    y = (py + (sy + 0.5) / n_side) * scale
                    colour = None
                    for shape, col, outlined in layers:
                        d = shape(x, y)
                        if d < 0:
                            if callable(col):     # a picture (BoB's face): colour by place
                                colour = col(x, y) or colour
                            else:
                                colour = BLACK if outlined and d > -LINE else col
                    if colour:
                        acc[0] += colour[0]
                        acc[1] += colour[1]
                        acc[2] += colour[2]
                        acc[3] += 1
            a = acc[3] / (n_side * n_side)
            if a:
                row.append((acc[0] / acc[3], acc[1] / acc[3], acc[2] / acc[3], a))
            else:
                row.append((0, 0, 0, 0))
        rows.append(row)
    return rows


# ---------- BoB's real face (from face.h) ----------
def find_face_h():
    """face.h is in bobos-commands, next to this folder (or in ~/BoBOS/src)"""
    here = os.path.dirname(os.path.abspath(__file__))
    for path in (os.path.join(here, "..", "bobos-commands", "face.h"),
                 os.path.expanduser("~/BoBSH/bobos-commands/face.h"),
                 os.path.expanduser("~/BoBOS/src/face.h")):
        if os.path.exists(path):
            return path
    sys.exit("I can't find face.h (BoB's face). It should be in ~/BoBSH/bobos-commands/")


def read_face(mood):
    """BoB's 32 x 32 face for a mood ("HAPPY", "SAD"...): 32 strings of G, K and ."""
    text = open(find_face_h()).read()
    block = text[text.index("[FACE_%s]" % mood):]
    return [line for line in block.split('"')[1::2][:32]]


COLOURS = {"G": GREEN, "K": BLACK}


def bob(mood, x0, y0, x1, y1):
    """a layer: BoB's real face, stretched to fill x0,y0 - x1,y1"""
    art = read_face(mood)
    size = len(art)

    def where(x, y):                              # how far from the square's edge
        return max(x0 - x, x - x1, y0 - y, y - y1)

    def colour(x, y):                             # which of his pixels is here?
        c = art[int((y - y0) / (y1 - y0) * size)][int((x - x0) / (x1 - x0) * size)]
        return COLOURS.get(c)                     # "." = see-through
    return (where, colour, False)


# ---------- the cursors ----------
# the arrow, Bibata style: no tail, just the tip with a notch at the bottom
ARROW = [(2.6, 2.6), (4.0, 23.5), (9.0, 18.0), (17.5, 16.5)]


def arrow_layers():
    """the normal arrow: BoB green with a black outline, no tail (like Bibata)"""
    arrow = rounded(polygon(ARROW), 1.3)
    shine = rounded(polygon([(3.9, 6.2), (3.9, 8.6), (5.8, 7.6)]), 0.4)
    return [(arrow, GREEN, True), (shine, LIGHT, False)]


def hand_layers():
    """the link hand: BoB's hand is a square (green, outlined, a little shine).
    The click spot is its top-left corner, like the arrow's tip."""
    return [(box(2, 2, 18, 18, 2.4), GREEN, True),
            (box(4.2, 4.2, 7.4, 5.6, 0.6), LIGHT, False)]


def text_layers():
    """the text cursor: a green I"""
    beam = union(line(16, 5, 16, 27, 1.9),
                 line(11, 4, 15, 5.5, 1.9), line(21, 4, 17, 5.5, 1.9),
                 line(11, 28, 15, 26.5, 1.9), line(21, 28, 17, 26.5, 1.9))
    return [(beam, GREEN, True)]


def wait_layers(frame, frames):
    """waiting: happy BoB with a ring spinning around him"""
    turn = frame / frames
    return [(ring(16, 16, 13, 3.2), (40, 40, 40), False),           # the track (dark)
            (arc(16, 16, 13, 3.6, turn - 0.25, 0.33), GREEN, True),  # the spinning piece
            bob("HAPPY", 9, 9, 23, 23)]


def progress_layers(frame, frames):
    """busy but you can still click: the arrow + a small spinning BoB"""
    turn = frame / frames
    small = [(ring(22.4, 22.4, 7.9, 1.9), (40, 40, 40), False),
             (arc(22.4, 22.4, 7.9, 2.4, turn - 0.25, 0.33), GREEN, True)]
    small.append(bob("HAPPY", 17.6, 17.6, 27.2, 27.2))
    return [(rounded(polygon([(p[0] * 0.78, p[1] * 0.78) for p in ARROW]), 0.8), GREEN, True)] + small


def cross_layers():
    """crosshair: a green +, with a dot in the middle"""
    plus = union(line(16, 3, 16, 12.5, 1.6), line(16, 19.5, 16, 29, 1.6),
                 line(3, 16, 12.5, 16, 1.6), line(19.5, 16, 29, 16, 1.6))
    return [(plus, GREEN, True), (circle(16, 16, 1.3), BLACK, False)]


def no_layers():
    """not allowed: sad BoB with a red no-sign"""
    return [(ring(16, 16, 12.5, 3.6), RED, True),
            (line(7.6, 7.6, 24.4, 24.4, 1.8), RED, True),     # behind BoB, so his face shows
            bob("SAD", 9, 9, 23, 23)]


def help_layers():
    """help: a small arrow, sad (confused) BoB and a green ?"""
    q = union(arc(23.5, 6.8, 3.4, 3.2, 0.5, 0.75),
              line(23.5, 10.2, 23.5, 11.6, 1.6), circle(23.5, 14.8, 1.8))
    return [(rounded(polygon([(p[0] * 0.75, p[1] * 0.75) for p in ARROW]), 1.0), GREEN, True),
            (q, GREEN, True),
            bob("SAD", 15.5, 17.5, 29.5, 31.5)]


# ---------- resize, move and friends ----------
HEAD = 6.2                        # half the width of an arrow head


def head_up(tip_y, cx=16):
    """an arrow head pointing up, its point at tip_y"""
    return rounded(polygon([(cx, tip_y + 1.0), (cx + HEAD, tip_y + 7.2), (cx - HEAD, tip_y + 7.2)]), 0.9)


def double_arrow(degrees):
    """<-->: up and down, turned by degrees (0 = up/down, 90 = left/right, 45 = diagonal)"""
    shape = union(line(16, 9, 16, 23, 1.6), head_up(3.2), turned(head_up(3.2), 180))
    return [(turned(shape, degrees), GREEN, True)]


def side_arrow(degrees):
    """an arrow going up to a line (resize one edge), turned by degrees"""
    shape = union(line(9, 4.2, 23, 4.2, 1.5),                 # the edge
                  head_up(7.6), line(16, 13, 16, 27.5, 1.6))   # the arrow
    return [(turned(shape, degrees), GREEN, True)]


def corner_arrow(degrees):
    """an arrow going to a corner (resize a corner): made for top-left, turned by degrees"""
    shape = union(line(4.5, 4.5, 14.5, 4.5, 1.5), line(4.5, 4.5, 4.5, 14.5, 1.5),   # the corner
                  turned(union(head_up(7.0), line(16, 12, 16, 24.5, 1.6)), -45, 16, 16))
    return [(turned(shape, degrees), GREEN, True)]


def split_arrow(degrees):
    """<-||->: column resize (made left/right), turned by degrees"""
    shape = union(line(14.2, 6, 14.2, 26, 1.3), line(17.8, 6, 17.8, 26, 1.3),
                  turned(head_up(2.2), -90), line(4.5, 16, 12.5, 16, 1.6),
                  turned(head_up(2.2), 90), line(19.5, 16, 27.5, 16, 1.6))
    return [(turned(shape, degrees), GREEN, True)]


def move_layers():
    """move: arrows to all 4 sides"""
    small = 4.8
    def head(deg):
        return turned(rounded(polygon([(16, 2.6), (16 + small, 8.4), (16 - small, 8.4)]), 0.8), deg)
    shape = union(line(16, 7, 16, 25, 1.5), line(7, 16, 25, 16, 1.5),
                  head(0), head(90), head(180), head(270))
    return [(shape, GREEN, True)]


def grab_layers():
    """grab: BoB's square hand, ready"""
    return [(box(8, 8, 24, 24, 2.4), GREEN, True),
            (box(10.2, 10.2, 13.4, 11.6, 0.6), LIGHT, False)]


def grabbing_layers():
    """grabbing: BoB's square hand squished (holding on)"""
    return [(box(6, 10.5, 26, 21.5, 2.4), GREEN, True),
            (box(8.2, 12.6, 11.4, 14.0, 0.6), LIGHT, False)]


def badge_arrow():
    """the arrow, a bit smaller, for cursors with a little sign next to it"""
    return [(rounded(polygon([(p[0] * 0.8, p[1] * 0.8) for p in ARROW]), 1.0), GREEN, True)]


def copy_layers():
    """copy (drag and drop): arrow + a square with +"""
    plus = union(line(23.5, 19.5, 23.5, 27.5, 0.8), line(19.5, 23.5, 27.5, 23.5, 0.8))
    return badge_arrow() + [(box(17, 17, 30, 30, 2.2), GREEN, True), (plus, BLACK, False)]


def alias_layers():
    """link (drag and drop): arrow + a square with a curved arrow"""
    bend = arc(25.6, 26.6, 4.6, 1.5, 0.5, 0.25)
    tip = rounded(polygon([(24.6, 19.4), (28.6, 22.0), (24.6, 24.6)]), 0.3)
    return badge_arrow() + [(box(17, 17, 30, 30, 2.2), GREEN, True),
                            (bend, BLACK, False), (tip, BLACK, False)]


def menu_layers():
    """right-click menu: arrow + a little menu with 3 lines"""
    lines = union(line(19.5, 19.5, 27.5, 19.5, 0.7), line(19.5, 23.5, 27.5, 23.5, 0.7),
                  line(19.5, 27.5, 27.5, 27.5, 0.7))
    return badge_arrow() + [(box(16.5, 16, 30.5, 31, 1.8), GREEN, True), (lines, BLACK, False)]


def zoom_layers(sign):
    """zoom in (+) or out (-): a magnifying glass"""
    glass = union(ring(13, 13, 8.2, 3.2), line(19.5, 19.5, 28, 28, 2.3))
    mark = line(9, 13, 17, 13, 0.9)
    if sign == "+":
        mark = union(mark, line(13, 9, 13, 17, 0.9))
    return [(glass, GREEN, True), (mark, BLACK, False)]


def right_arrow_layers():
    """the arrow for left-handed menus: pointing the other way"""
    return [(rounded(polygon([(32 - x, y) for x, y in ARROW]), 1.3), GREEN, True)]


def vtext_layers():
    """vertical text: the I lying down"""
    return [(turned(text_layers()[0][0], 90), GREEN, True)]


def cell_layers():
    """cell (spreadsheets): a fat +"""
    return [(union(line(16, 5.5, 16, 26.5, 2.6), line(5.5, 16, 26.5, 16, 2.6)), GREEN, True)]


# name -> (drawing, hotspot on the 32 paper, frames, ms per frame, other names it's known by)
CURSORS = {
    "left_ptr": (arrow_layers, (1.7, 1.7), 1, 0,
                 ["default", "arrow", "top_left_arrow", "left-arrow"]),
    "hand2": (hand_layers, (2.6, 2.6), 1, 0,
              ["pointer", "hand", "hand1", "pointing_hand",
               "e29285e634086352946a0e7090d73106", "9d800788f1b08800ae810202380a0822"]),
    "xterm": (text_layers, (16, 16), 1, 0, ["text", "ibeam"]),
    "watch": (wait_layers, (16, 16), 16, 70, ["wait"]),
    "left_ptr_watch": (progress_layers, (1.2, 1.2), 16, 70,
                       ["progress", "half-busy", "08e8e1c95fe2fc01f976f1e063a24ccd",
                        "3ecb610c1bf2410f44200f48c40d3599"]),
    "crosshair": (cross_layers, (16, 16), 1, 0, ["cross", "tcross"]),
    "not-allowed": (no_layers, (16, 16), 1, 0,
                    ["crossed_circle", "forbidden", "no-drop", "dnd-no-drop", "dnd-none", "circle",
                     "03b6e0fcb3499374a867c041f52298f0"]),
    "question_arrow": (help_layers, (1.3, 1.3), 1, 0,
                       ["help", "whats_this", "left_ptr_help", "5c6cd98b3f3ebcb1f9c7f1c204630408",
                        "d9ce0ab605698f320427677b8b31cfe2"]),
    # resizing: <-> in 4 directions
    "sb_v_double_arrow": (lambda: double_arrow(0), (16, 16), 1, 0,
                          ["ns-resize", "v_double_arrow", "size_ver", "double_arrow",
                           "00008160000006810000408080010102"]),
    "sb_h_double_arrow": (lambda: double_arrow(90), (16, 16), 1, 0,
                          ["ew-resize", "h_double_arrow", "size_hor", "028006030e0e7ebffc7f7070c0600140"]),
    "bd_double_arrow": (lambda: double_arrow(-45), (16, 16), 1, 0,
                        ["nwse-resize", "size_fdiag", "c7088f0f3e6c8088236ef8e1e3e70000"]),
    "fd_double_arrow": (lambda: double_arrow(45), (16, 16), 1, 0,
                        ["nesw-resize", "size_bdiag", "fcf1c3c7cd4491d801f1e1c78f100000"]),
    # resizing one edge or one corner
    "top_side": (lambda: side_arrow(0), (16, 16), 1, 0, ["n-resize"]),
    "right_side": (lambda: side_arrow(90), (16, 16), 1, 0, ["e-resize"]),
    "bottom_side": (lambda: side_arrow(180), (16, 16), 1, 0, ["s-resize"]),
    "left_side": (lambda: side_arrow(270), (16, 16), 1, 0, ["w-resize"]),
    "top_left_corner": (lambda: corner_arrow(0), (16, 16), 1, 0, ["nw-resize", "ul_angle"]),
    "top_right_corner": (lambda: corner_arrow(90), (16, 16), 1, 0, ["ne-resize", "ur_angle"]),
    "bottom_right_corner": (lambda: corner_arrow(180), (16, 16), 1, 0, ["se-resize", "lr_angle"]),
    "bottom_left_corner": (lambda: corner_arrow(270), (16, 16), 1, 0, ["sw-resize", "ll_angle"]),
    # resizing columns and rows (tables, split views)
    "col-resize": (lambda: split_arrow(0), (16, 16), 1, 0,
                   ["split_h", "14fef782d02440884392942c11205230"]),
    "row-resize": (lambda: split_arrow(90), (16, 16), 1, 0,
                   ["split_v", "2870a09082c103050810ffdffffe0204"]),
    # moving and grabbing
    "fleur": (move_layers, (16, 16), 1, 0,
              ["move", "all-scroll", "size_all", "pointer-move", "dnd-move",
               "4498f0e0c1937ffe01fd06f973665830", "9081237383d90e509aa00f00170e968f"]),
    "openhand": (grab_layers, (16, 16), 1, 0, ["grab", "5aca4d189052212118709018842178c0"]),
    "closedhand": (grabbing_layers, (16, 16), 1, 0, ["grabbing", "208530c400c041818281048008011002"]),
    # drag and drop, menus
    "copy": (copy_layers, (1.4, 1.4), 1, 0,
             ["dnd-copy", "1081e37283d90000800003c07f3ef6bf", "6407b0e94181790501fd1e167b474872",
              "b66166c04f8c3109214a4fbd64a50fc8"]),
    "alias": (alias_layers, (1.4, 1.4), 1, 0,
              ["link", "dnd-link", "3085a0e285430894940527032f8b26df", "640fb0e74195791501fd1ed57b41487f",
               "a2a266d0498c3104214a47bd64ab0fc8"]),
    "context-menu": (menu_layers, (1.4, 1.4), 1, 0, []),
    # zooming
    "zoom-in": (lambda: zoom_layers("+"), (13, 13), 1, 0, ["zoom_in"]),
    "zoom-out": (lambda: zoom_layers("-"), (13, 13), 1, 0, ["zoom_out"]),
    # the rest
    "right_ptr": (right_arrow_layers, (30.3, 1.7), 1, 0, ["right-arrow"]),
    "vertical-text": (vtext_layers, (16, 16), 1, 0, []),
    "cell": (cell_layers, (16, 16), 1, 0, ["plus"]),
}


# ---------- writing files ----------
def xcursor(images):
    """images: list of (size, width, height, xhot, yhot, delay_ms, rows) -> Xcursor file bytes.
    The format: a small header, a table of contents, then each picture with its pixels
    as 32-bit numbers (alpha, red, green, blue; colours already multiplied by alpha)."""
    header = 16
    toc = 12 * len(images)
    out = struct.pack("<4sIII", b"Xcur", header, 0x10000, len(images))
    pos = header + toc
    chunks = []
    for size, w, h, xh, yh, delay, rows in images:
        px = bytearray()
        for row in rows:
            for r, g, b, a in row:
                A = int(round(a * 255))
                px += struct.pack("<I", (A << 24) | (int(r * a) << 16) | (int(g * a) << 8) | int(b * a))
        chunk = struct.pack("<IIIIIIIII", 36, 0xfffd0002, size, 1, w, h, xh, yh, delay) + bytes(px)
        out += struct.pack("<III", 0xfffd0002, size, pos)
        chunks.append(chunk)
        pos += len(chunk)
    return out + b"".join(chunks)


def png(rows, path):
    """save a picture as PNG (for the preview)"""
    raw = b"".join(b"\0" + bytes(c for r, g, b, a in row for c in (int(r), int(g), int(b), int(a * 255)))
                   for row in rows)
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    h, w = len(rows), len(rows[0])
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    theme = os.path.join(here, "BoB")
    cursors = os.path.join(theme, "cursors")
    shutil.rmtree(theme, ignore_errors=True)
    os.makedirs(cursors)
    preview = []                                   # (for --preview) the 128-pixel pictures
    for name, (draw, hot, frames, delay, others) in CURSORS.items():
        print("drawing", name, "..." if frames == 1 else "(%d frames) ..." % frames)
        images = []
        for size in SIZES:
            for f in range(frames):
                layers = draw(f, frames) if frames > 1 else draw()
                rows = paint(layers, size)
                xh, yh = (min(int(hot[0] * size / 32), size - 1), min(int(hot[1] * size / 32), size - 1))
                images.append((size, size, size, xh, yh, delay, rows))
                if size == 128 and f == 0:
                    preview.append(rows)
        with open(os.path.join(cursors, name), "wb") as fh:
            fh.write(xcursor(images))
        for other in others:                       # the same cursor under its other names
            os.symlink(name, os.path.join(cursors, other))
    with open(os.path.join(theme, "index.theme"), "w") as fh:
        fh.write("[Icon Theme]\nName=BoB\nComment=BoB's green mouse cursors\nInherits=Bibata-Modern-Classic,Adwaita\n")
    print("made", theme)

    if "--preview" in sys.argv:                    # all of them, 8 in a row, on grey
        gap, per_row = 12, 8
        lines_ = (len(preview) + per_row - 1) // per_row
        w = per_row * (128 + gap) + gap
        canvas = [[(200, 200, 205, 1.0)] * w for _ in range(lines_ * (128 + gap) + gap)]
        for i, rows in enumerate(preview):
            ox, oy = gap + (i % per_row) * (128 + gap), gap + (i // per_row) * (128 + gap)
            for y, row in enumerate(rows):
                for x, (r, g, b, a) in enumerate(row):
                    if a:
                        br, bg, bb, _ = canvas[oy + y][ox + x]
                        canvas[oy + y][ox + x] = (r * a + br * (1 - a), g * a + bg * (1 - a),
                                                  b * a + bb * (1 - a), 1.0)
        png(canvas, os.path.join(here, "preview.png"))
        print("saved", os.path.join(here, "preview.png"))

    if "--install" in sys.argv:
        dest = os.path.expanduser("~/.icons/BoB")
        shutil.rmtree(dest, ignore_errors=True)
        shutil.copytree(theme, dest, symlinks=True)
        print("installed to", dest)
        print("now pick it: Menu > Themes > Mouse Pointer > BoB")


if __name__ == "__main__":
    main()
