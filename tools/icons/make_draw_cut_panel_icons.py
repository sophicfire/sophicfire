#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Sophicfire's own icons for the DrawCut panel (card DCUT-3, docs/commands/draw_cut.md): the panel's tab, the modes,
shapes, how a shape is drawn, the alignments, the depths, the modifiers, the switches and the buttons. Writes
assets/icons/<id>.svg. Drawn here from simple shapes in the house style (docs/图标规范.md, docs/commands/ui_placement.md):
ink #17191C outlines, white and pale grey fills, a red #E8472B accent for what the button does."""
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', '..', 'assets', 'icons')
# Card PROV: the copyright and licence lines every icon carries above its <svg> (tools/license/add_copyright.py).
COPYRIGHT_HEADER = '<!-- Copyright (c) 2026 Wendong Wang -->\n<!-- SPDX-License-Identifier: MPL-2.0 -->\n'
INK, RED, WHITE = '#17191C', '#E8472B', '#FFFFFF'
G1, G2, G4 = '#EEF0EE', '#D3D6D2', '#8A8F94'  # light side, dark side, dashes
PALE_RED = '#FBD3C8'
J = 'stroke-linejoin="round"'


def f(v):
    return f'{v:.2f}'.rstrip('0').rstrip('.')


def poly(pts, fill, stroke=INK, sw=1.1, closed=True, extra=''):
    d = 'M' + ' L'.join(f'{f(x)} {f(y)}' for x, y in pts) + (' Z' if closed else '')
    s = f' stroke="{stroke}" stroke-width="{f(sw)}" stroke-linecap="round" {J}' if stroke else ''
    return f'<path d="{d}" fill="{fill}"{s}{extra}/>'


def line(d, stroke=INK, sw=1.25, extra=''):
    return f'<path d="{d}" fill="none" stroke="{stroke}" stroke-width="{f(sw)}" stroke-linecap="round" {J}{extra}/>'


def dashed(d, stroke=G4, sw=1.0):
    return line(d, stroke, sw, ' stroke-dasharray="1.6 1.4"')


def circle(x, y, r, fill, stroke=INK, sw=1.1):
    s = f' stroke="{stroke}" stroke-width="{f(sw)}"' if stroke else ''
    return f'<circle cx="{f(x)}" cy="{f(y)}" r="{f(r)}" fill="{fill}"{s}/>'


def rect(x, y, w, h, fill, stroke=INK, sw=1.1, rx=0):
    s = f' stroke="{stroke}" stroke-width="{f(sw)}" {J}' if stroke else ''
    r = f' rx="{f(rx)}"' if rx else ''
    return f'<rect x="{f(x)}" y="{f(y)}" width="{f(w)}" height="{f(h)}"{r} fill="{fill}"{s}/>'


def head(x, y, dx, dy, size=2.0, fill=RED):
    n = math.hypot(dx, dy)
    ux, uy = dx / n, dy / n
    bx, by = x - ux * size * 1.4, y - uy * size * 1.4
    return poly([(x, y), (bx - uy * size, by + ux * size), (bx + uy * size, by - ux * size)], fill, None)


def iso(x, y, s, h, top=WHITE, left=G1, right=G2):
    # An iso block: (x, y) the middle of its top face, s its half width, h its height.
    t = [(x - s, y), (x, y - s / 2), (x + s, y), (x, y + s / 2)]
    l = [(x - s, y), (x, y + s / 2), (x, y + s / 2 + h), (x - s, y + h)]
    r = [(x, y + s / 2), (x + s, y), (x + s, y + h), (x, y + s / 2 + h)]
    return poly(l, left) + poly(r, right) + poly(t, top)


def diamond(x, y, s, fill, stroke=INK, sw=1.1):
    return poly([(x - s, y), (x, y - s / 2), (x + s, y), (x, y + s / 2)], fill, stroke, sw)


def face(extra):
    # A pale face to draw a shape on (the shape buttons).
    return rect(3, 3, 18, 18, G1, INK, 1.0, 2) + extra


def section(extra, slot=True):
    # A block cut through (a section): grey with a slot from its top.
    return extra


ICONS = {}


def icon(name, about, body):
    ICONS[name] = (about, body)


# ---- the panel's tab
icon('panel.draw_cut', 'the DrawCut panel: a panel of icon buttons, the first row\'s chosen one red',
     rect(3.5, 3, 17, 18, WHITE, INK, 1.1, 2) +
     rect(5.5, 5.5, 4, 4, PALE_RED, RED, 1.1, 0.8) + rect(10.5, 5.5, 4, 4, G1, INK, 0.9, 0.8) + rect(15.5, 5.5, 3, 4, G1, INK, 0.9, 0.8) +
     rect(5.5, 11, 4, 4, G1, INK, 0.9, 0.8) + rect(10.5, 11, 4, 4, G1, INK, 0.9, 0.8) +
     line('M5.5 18 H18.5', INK, 1.1) + circle(12, 18, 1.2, RED, None))

# ---- modes
icon('drawcut.mode_cut', 'Cut: a block with a pocket taken out of its top (red rim)',
     iso(12, 9.5, 8.5, 7) + poly([(8, 9.5), (12, 7.5), (16, 9.5), (12, 11.5)], G2, RED, 1.4) + line('M8 9.5 L8 11 L12 13 L16 11 L16 9.5', INK, 0.8))
icon('drawcut.mode_join', 'Join: a red block added onto a block\'s top',
     iso(12, 12, 8.5, 6) + poly([(9, 7.5), (12, 6), (15, 7.5), (15, 11.5), (12, 13), (9, 11.5)], PALE_RED, RED, 1.2) +
     line('M9 7.5 L12 9 L15 7.5 M12 9 V13', RED, 1.1))
icon('drawcut.mode_slice', 'Slice: a block with a piece cut off and lifted away (red), a piece of its own',
     iso(11, 13, 8, 6) + poly([(13, 5.5), (16.5, 3.8), (20, 5.5), (20, 8.5), (16.5, 10.2), (13, 8.5)], PALE_RED, RED, 1.2) +
     line('M13 5.5 L16.5 7.2 L20 5.5 M16.5 7.2 V10.2', RED, 1.0) + dashed('M15 12 L17 11'))
icon('drawcut.mode_intersect', 'Intersect: two shapes overlapping, only the red overlap kept',
     rect(3.5, 6, 11, 11, G1, INK, 1.1, 1) + rect(9.5, 3.5, 11, 11, G1, INK, 1.1, 1) + rect(9.5, 6, 5, 8.5, RED, INK, 1.1))
icon('drawcut.mode_inset', 'Inset: a plate pressed into a face, a red slot round it',
     iso(12, 9.5, 8.5, 7) + diamond(12, 9.5, 5.2, G2, RED, 1.3) + diamond(12, 10.3, 3.2, WHITE, INK, 0.9))
icon('drawcut.mode_knife', 'Knife: a red line scored across a face, nothing taken away',
     iso(12, 10.5, 8.5, 6) + line('M6.5 11.5 L14 7.6', RED, 1.6) + poly([(14, 7.6), (20, 2.6), (21, 4), (15.4, 8.6)], WHITE, INK, 1.0))
icon('drawcut.mode_make', 'Make: only the cutter, a red block of its own, nothing cut',
     iso(12, 8, 7, 9, PALE_RED, PALE_RED, '#F4B8A8').replace(f'stroke="{INK}"', f'stroke="{RED}"') +
     dashed('M3 20.5 H21'))

# ---- shapes
icon('drawcut.shape_rect', 'Rect: a red rectangle on a face', face(rect(6, 7.5, 12, 9, 'none', RED, 1.75)))
icon('drawcut.shape_circle', 'Circle: a red circle on a face', face(circle(12, 12, 5.5, 'none', RED, 1.75)))
icon('drawcut.shape_polygon', 'Polygon: a red hexagon on a face',
     face(poly([(12 + 6 * math.cos(math.radians(a)), 12 + 6 * math.sin(math.radians(a))) for a in range(30, 390, 60)], 'none', RED, 1.75)))
icon('drawcut.shape_polyline', 'Polyline: red straight segments clicked point by point',
     face(line('M6 17 L8.5 7 L14 12 L18 6.5', RED, 1.6) + ''.join(rect(x - 1.2, y - 1.2, 2.4, 2.4, WHITE, INK, 0.9) for x, y in [(6, 17), (8.5, 7), (14, 12), (18, 6.5)])))
icon('drawcut.shape_custom', 'Custom: any closed curve (a curve or an earlier cutter) as the outline',
     face(line('M7 14 C5 9 9 5.5 12.5 7.5 C15 9 17.5 6 18 10 C18.5 14 16 18 12 17 C9.5 16.5 8.5 17.5 7 14 Z', RED, 1.6)))

# ---- drawing
icon('drawcut.from_corner', 'From Corner: a rectangle drawn from one corner (red dot) to the other',
     rect(5, 7, 14, 10, 'none', INK, 1.25) + circle(5, 17, 1.8, RED, None) + line('M7 15.5 L16.5 8.5', RED, 1.2) + head(17.5, 7.8, 1.3, -1, 1.6))
icon('drawcut.from_center', 'From Center: a rectangle drawn from its middle (red dot) out to a corner',
     rect(5, 7, 14, 10, 'none', INK, 1.25) + circle(12, 12, 1.8, RED, None) + line('M13.5 11 L17 8.5', RED, 1.2) + head(18.3, 7.6, 1.3, -0.9, 1.6) +
     dashed('M12 12 L5 17'))
icon('drawcut.square', 'Square: the rectangle kept square, equal sides marked red',
     rect(6, 6, 12, 12, 'none', INK, 1.4) + line('M12 4.6 V7.4 M12 16.6 V19.4 M4.6 12 H7.4 M16.6 12 H19.4', RED, 1.5))
icon('drawcut.align_surface', 'Align to Surface: drawn on the face under the click, square to it (red normal)',
     line('M3 17 C8 12.5 16 12.5 21 17', INK, 1.4) + line('M12 13.6 V5.5', RED, 1.5) + head(12, 4, 0, -1, 2.0) + line('M9.5 13.9 L14.5 13.9', RED, 1.2))
icon('drawcut.align_view', 'Align to View: drawn flat to the screen (a view frame) and cut straight through',
     rect(3.5, 4.5, 17, 13, WHITE, INK, 1.2, 1.5) + rect(8, 8, 8, 6, 'none', RED, 1.6) + line('M9 20 H15 M12 17.5 V20', INK, 1.2))
icon('drawcut.align_cplane', 'Align to CPlane: drawn on the construction plane (its grid)',
     diamond(12, 13, 9, G1, INK, 1.1) + dashed('M7.5 10.75 L16.5 15.25 M7.5 15.25 L16.5 10.75 M12 8.5 V17.5') + diamond(12, 13, 3.6, 'none', RED, 1.5))
icon('drawcut.align_object', 'Align to Object: along the object\'s own axes (a turned block with its red axis)',
     poly([(5, 11), (12, 6.5), (19, 10), (12, 14.5)], WHITE) + poly([(5, 11), (12, 14.5), (12, 19.5), (5, 16)], G1) + poly([(12, 14.5), (19, 10), (19, 15), (12, 19.5)], G2) +
     line('M12 10.5 L20.5 5.2', RED, 1.4) + head(21.5, 4.5, 1.6, -1, 1.8))

# ---- depth
icon('drawcut.depth_through', 'Through: cut all the way through the object (red arrow out the far side)',
     rect(3.5, 8, 17, 8, G1, INK, 1.2) + rect(9.5, 8, 5, 8, WHITE, None) + line('M9.5 8 V16 M14.5 8 V16', INK, 1.0) +
     line('M12 3 V18.5', RED, 1.5) + head(12, 21, 0, 1, 2.0))
icon('drawcut.depth_toface', 'To Face: cut down to the next face inside (red arrow stopping at it)',
     rect(3.5, 5, 17, 4, G1, INK, 1.1) + rect(3.5, 15, 17, 4, G1, INK, 1.1) + dashed('M3.5 12 H20.5') +
     line('M12 2.5 V12.5', RED, 1.5) + head(12, 15, 0, 1, 2.0))

# ---- modifiers
icon('drawcut.array', 'Array: the cutter repeated in a row (red copies)',
     ''.join(rect(x, 8, 3.6, 8, 'none' if i else PALE_RED, RED, 1.4, 0.8) for i, x in enumerate([3.5, 10.2, 16.9])) + dashed('M3 19 H21'))
icon('drawcut.radial', 'Radial: copies round a middle point (red)',
     circle(12, 12, 1.3, INK, None) + ''.join(circle(12 + 7 * math.cos(math.radians(a)), 12 + 7 * math.sin(math.radians(a)), 1.9, PALE_RED if a == -90 else 'none', RED, 1.3) for a in range(-90, 270, 60)) +
     dashed('M12 12 L12 5'))
for axis, about, body in [
        ('x', 'Mirror X: the cut copied across the object\'s middle along X (dashed line), red halves left and right',
         dashed('M12 3 V21') + poly([(10, 7), (4, 12), (10, 17)], PALE_RED, RED, 1.3) + poly([(14, 7), (20, 12), (14, 17)], 'none', RED, 1.3)),
        ('y', 'Mirror Y: the cut copied across the object\'s middle along Y (dashed line), red halves above and below',
         dashed('M3 12 H21') + poly([(7, 10), (12, 4), (17, 10)], PALE_RED, RED, 1.3) + poly([(7, 14), (12, 20), (17, 14)], 'none', RED, 1.3)),
        ('z', 'Mirror Z: the cut copied to the far side (top and bottom of the block), red',
         iso(12, 9, 8, 7) + diamond(12, 9, 3.2, G2, RED, 1.3) + dashed('M3.5 12.5 L12 16.75 L20.5 12.5') + line('M12 17.5 V21', RED, 1.2) + head(12, 22.4, 0, 1, 1.5))]:
    icon('drawcut.mirror_' + axis, about, body)
icon('drawcut.fillet', 'Fillet: the corners rounded (red arc)',
     line('M5 19 V10 Q5 5 10 5 H19', INK, 1.4) + line('M5 10 Q5 5 10 5', RED, 2.0) + dashed('M5 10 V5 H10'))
icon('drawcut.chamfer', 'Chamfer: the corners cut flat (red bevel)',
     line('M5 19 V10 L10 5 H19', INK, 1.4) + line('M5 10 L10 5', RED, 2.0) + dashed('M5 10 V5 H10'))
for side, about, top, bot in [('top', 'Side Top: the rims at the face rounded (red, top)', True, False),
                              ('bottom', 'Side Bottom: the rims at the floor rounded (red, bottom)', False, True),
                              ('both', 'Side Both: the rims at the face and at the floor rounded (red)', True, True)]:
    b = poly([(3, 5), (8, 5), (8, 16), (16, 16), (16, 5), (21, 5), (21, 20), (3, 20)], G1, INK, 1.1)
    if top:
        b += line('M5.5 5 Q8 5 8 7.5 M16 7.5 Q16 5 18.5 5', RED, 2.0)
    if bot:
        b += line('M8 13.5 Q8 16 10.5 16 M13.5 16 Q16 16 16 13.5', RED, 2.0)
    icon('drawcut.side_' + side, about, b)
icon('drawcut.thickness', 'Thickness: the outline made a band (an open line a slot, a closed one a frame), red band',
     rect(4, 5, 16, 14, PALE_RED, RED, 1.3, 1) + rect(7.5, 8.5, 9, 7, G1, RED, 1.3, 0.5))
icon('drawcut.taper', 'Taper: the cut\'s walls drafted in going down (red slanted walls)',
     poly([(3, 5), (7.5, 5), (10, 17), (14, 17), (16.5, 5), (21, 5), (21, 20), (3, 20)], G1, INK, 1.1) + line('M7.5 5 L10 17 M16.5 5 L14 17', RED, 1.8))
icon('drawcut.wedge', 'Wedge: the cut\'s floor sloping up to the face from part way along (red slope)',
     poly([(3, 5), (6, 5), (6, 16), (11, 16), (19, 5), (21, 5), (21, 20), (3, 20)], G1, INK, 1.1) + line('M11 16 L19 5', RED, 1.8) + circle(11, 16, 1.4, RED, None))
icon('drawcut.angle', 'Angle: the shape turned on the face (red turn)',
     dashed('M4 16 H20') + poly([(6, 16), (17, 9.6), (19.5, 13.9), (8.5, 20.3)], 'none', INK, 1.3) + line('M14 16 A8 8 0 0 0 13 12', RED, 1.5))

# ---- switches and buttons
icon('drawcut.live', 'Live: the cut stays live, the cutter can be changed later (a cutter with a red loop arrow)',
     rect(4, 9, 10, 10, 'none', INK, 1.3, 1) + line('M15 7 A5 5 0 1 1 10 3.5', RED, 1.5) + head(9, 3.6, -1, 0, 1.6))
icon('drawcut.preview', 'Preview: show the cut while drawing (an eye with a red pupil)',
     line('M2.5 12 Q12 3.5 21.5 12 Q12 20.5 2.5 12 Z', INK, 1.3) + circle(12, 12, 3.2, RED, INK, 1.0) + circle(12, 12, 1.1, INK, None))
icon('drawcut.grid', 'Grid: the face grid and its snap points (a red snap point on a grid)',
     rect(3.5, 3.5, 17, 17, WHITE, INK, 1.1, 1) + dashed('M9.17 3.5 V20.5 M14.83 3.5 V20.5 M3.5 9.17 H20.5 M3.5 14.83 H20.5') + circle(14.83, 9.17, 2.0, RED, None))
icon('drawcut.apply', 'Apply: make the cut (Enter), a red check',
     circle(12, 12, 9, WHITE, INK, 1.2) + line('M7.5 12.5 L10.8 15.8 L16.8 8.5', RED, 2.2))
icon('drawcut.cancel', 'Cancel: stop drawing (Escape), an ink cross',
     circle(12, 12, 9, WHITE, INK, 1.2) + line('M8.5 8.5 L15.5 15.5 M15.5 8.5 L8.5 15.5', INK, 1.8))
icon('drawcut.repeat', 'Repeat: the last cut again somewhere else (a red loop arrow round a cutter)',
     rect(8.5, 8.5, 7, 7, PALE_RED, RED, 1.3, 0.8) + line('M4.5 12 A7.5 7.5 0 0 1 18.2 7.5', INK, 1.4) + head(19.6, 9.6, 0.5, 1, 1.8, INK) +
     line('M19.5 12 A7.5 7.5 0 0 1 5.8 16.5', INK, 1.4) + head(4.4, 14.4, -0.5, -1, 1.8, INK))
icon('drawcut.rotate90', 'Rotate 90: turn the cutter a quarter turn (a red quarter arrow)',
     rect(4, 10, 9, 9, 'none', INK, 1.3, 0.8) + line('M8.5 7 A9 9 0 0 1 17 15.5', RED, 1.5) + head(17.2, 17.6, 0, 1, 1.8))


DCUT4_FROM = len(ICONS)  # the icons after this are card DCUT-4's


# ---- card DCUT-4: the common cuts (one click sets shape and options), and the new modes, shapes and options
def iso_top(x, y, s, h):
    # A block seen from above at an angle; returns (svg, the top face's four corners).
    return iso(x, y, s, h), [(x - s, y), (x, y - s / 2), (x + s, y), (x, y + s / 2)]


def on_top(cx, cy, pts):
    # Points given flat (u, v in -1..1) laid onto an iso top face centred at (cx, cy) of half width 8.
    return [(cx + 4.4 * (u - v), cy + 2.2 * (u + v)) for u, v in pts]


blk, _ = iso_top(12, 9, 9, 8)
icon('drawcut.preset_box_chamfer', 'Box with chamfered corners: a red rectangle with its corners cut, pocketed into a block',
     blk + poly(on_top(12, 9, [(-0.75, -0.45), (0.45, -0.45), (0.75, -0.15), (0.75, 0.45), (-0.45, 0.45), (-0.75, 0.15)]), G2, RED, 1.4))
icon('drawcut.preset_polyline_chamfer', 'Polyline with rounded corners: a red L-shaped outline with soft corners on a block',
     blk + line('M' + ' L'.join(f'{f(x)} {f(y)}' for x, y in on_top(12, 9, [(-0.8, -0.6), (0.6, -0.6)])) +
                ' Q' + ' '.join(f'{f(x)} {f(y)}' for x, y in on_top(12, 9, [(0.8, -0.6), (0.8, -0.35)])) +
                ' L' + ' '.join(f'{f(x)} {f(y)}' for x, y in on_top(12, 9, [(0.8, 0.7)])), RED, 1.7))
icon('drawcut.preset_array', 'Array: a grid of red slots in a block\'s top, three by two',
     blk + ''.join(poly(on_top(12, 9, [(u - 0.15, v - 0.15), (u + 0.15, v - 0.15), (u + 0.15, v + 0.15), (u - 0.15, v + 0.15)]), G2, RED, 1.1)
                   for u in (-0.55, 0, 0.55) for v in (-0.35, 0.35)))
icon('drawcut.preset_radial', 'Radial array: red holes round a middle point on a round top',
     line('M3 9 A9 4.5 0 0 0 21 9 V16 A9 4.5 0 0 1 3 16 Z', INK, 1.1).replace('fill="none"', f'fill="{G1}"') +
     line('M3 9 A9 4.5 0 0 1 21 9 A9 4.5 0 0 1 3 9 Z', INK, 1.1).replace('fill="none"', f'fill="{WHITE}"') +
     circle(12, 9, 0.9, INK, None) +
     ''.join(circle(12 + 6 * math.cos(math.radians(a)), 9 + 3 * math.sin(math.radians(a)), 1.15, G2, RED, 1.1) for a in range(0, 360, 60)))
icon('drawcut.preset_curve', 'NURBS curve cut: a red free curve with its control points, cut into a block',
     blk + line('M' + f'{f(on_top(12, 9, [(-0.8, 0.5)])[0][0])} {f(on_top(12, 9, [(-0.8, 0.5)])[0][1])}' +
                ' C' + ' '.join(f'{f(x)} {f(y)}' for x, y in on_top(12, 9, [(-0.6, -1.0), (0.4, 1.0), (0.8, -0.5)])), RED, 1.7) +
     ''.join(rect(x - 0.9, y - 0.9, 1.8, 1.8, WHITE, INK, 0.8) for x, y in on_top(12, 9, [(-0.6, -1.0), (0.4, 1.0)])))
icon('drawcut.preset_ring', 'Ring cut: a red ring groove (an annulus) in a block\'s top',
     blk + line('M5 9 A7 3.5 0 1 1 19 9 A7 3.5 0 1 1 5 9 Z', RED, 1.4).replace('fill="none"', f'fill="{G2}"') +
     line('M8.5 9 A3.5 1.75 0 1 1 15.5 9 A3.5 1.75 0 1 1 8.5 9 Z', INK, 1.0).replace('fill="none"', f'fill="{WHITE}"'))
icon('drawcut.preset_loop', 'Loop cut: a red groove running all the way round a block, like a panel seam',
     iso(12, 7, 8.5, 12) + line('M3.5 12.5 L12 16.75 L20.5 12.5', RED, 1.8) + dashed('M3.5 12.5 L12 8.25 L20.5 12.5', RED, 1.0))
icon('drawcut.mode_loop', 'Loop: a groove all the way round the object where a plane cuts it (red band round a block)',
     iso(12, 7, 8.5, 12) + poly([(3.5, 11.5), (12, 15.75), (20.5, 11.5), (20.5, 13.5), (12, 17.75), (3.5, 13.5)], G2, RED, 1.2))
icon('drawcut.shape_curve', 'Curve: a smooth red curve through clicked points (a NURBS curve)',
     face(line('M5.5 16 C7 6 12 6 12.5 12 S17.5 18 18.5 7.5', RED, 1.6) + ''.join(rect(x - 1.1, y - 1.1, 2.2, 2.2, WHITE, INK, 0.9) for x, y in [(5.5, 16), (12.5, 12), (18.5, 7.5)])))
icon('drawcut.shape_ring', 'Ring: a red ring (two circles) on a face',
     face(circle(12, 12, 6.2, PALE_RED, RED, 1.6) + circle(12, 12, 3.2, G1, RED, 1.3)))
icon('drawcut.corner_sharp', 'Corner Sharp: the outline\'s corners left sharp (red corner)',
     line('M5 19 V5 H19', INK, 1.4) + line('M5 10 V5 H10', RED, 2.0))
icon('drawcut.corner_round', 'Corner Round: the outline\'s corners rounded (red arc)',
     line('M5 19 V11 A6 6 0 0 1 11 5 H19', INK, 1.4) + line('M5 11 A6 6 0 0 1 11 5', RED, 2.0) + dashed('M5 11 V5 H11'))
icon('drawcut.corner_chamfer', 'Corner Chamfer: the outline\'s corners cut off (red cut)',
     line('M5 19 V11 L11 5 H19', INK, 1.4) + line('M5 11 L11 5', RED, 2.0) + dashed('M5 11 V5 H11'))
icon('drawcut.curve_through', 'Through: the curve passes through the points clicked (red curve on the points)',
     line('M4 17 C7 4 12 4 12 12 S17 20 20 7', RED, 1.6) + ''.join(circle(x, y, 1.5, WHITE, INK, 1.0) for x, y in [(4, 17), (12, 12), (20, 7)]))
icon('drawcut.curve_control', 'Control: the points pull the curve (a red curve inside its dashed control polygon)',
     dashed('M4 18 L8 5 L16 19 L20 6', G4, 1.0) + line('M4 18 C7 9 12 13 14 13.5 S18 10 20 6', RED, 1.6) +
     ''.join(rect(x - 1.2, y - 1.2, 2.4, 2.4, WHITE, INK, 0.9) for x, y in [(4, 18), (8, 5), (16, 19), (20, 6)]))
for name, about, groove in [
        ('square', 'Profile Square: the loop groove square in section (red)', [(9, 5), (9, 12), (15, 12), (15, 5)]),
        ('v', 'Profile V: the loop groove a V in section (red)', [(8, 5), (12, 13), (16, 5)])]:
    icon('drawcut.profile_' + name, about,
         poly([(3, 5)] + groove + [(21, 5), (21, 20), (3, 20)], G1, INK, 1.1) + line('M' + ' L'.join(f'{f(x)} {f(y)}' for x, y in groove), RED, 1.8))
icon('drawcut.profile_round', 'Profile Round: the loop groove round-bottomed in section (red)',
     poly([(3, 5), (9, 5), (9, 9), (15, 9), (15, 5), (21, 5), (21, 20), (3, 20)], G1, INK, 1.1).replace('L9 9 L15 9', 'L9 9 A3 3 0 0 0 15 9') +
     line('M9 5 V9 A3 3 0 0 0 15 9 V5', RED, 1.8))
icon('drawcut.loopplane_across', 'Across: the loop runs square to the face clicked, through the point (red ring round a block)',
     iso(12, 8, 8, 10) + line('M8 6 L8 16 L12 18 M16 10 V20', RED, 1.6) + circle(8, 6, 1.3, RED, None))
icon('drawcut.loopplane_face', 'Along the face: the loop runs round the object at a distance from the face clicked (red)',
     iso(12, 7, 8.5, 12) + dashed('M3.5 7 L12 11.25 L20.5 7', G4) + line('M3.5 10.5 L12 14.75 L20.5 10.5', RED, 1.6) +
     line('M21.5 7 V10.5', INK, 1.0))
icon('drawcut.pick_center', 'Pick Center: click the middle the radial copies go round (a red target)',
     circle(12, 12, 7, 'none', INK, 1.2) + circle(12, 12, 3.5, 'none', RED, 1.4) + line('M12 2.5 V7 M12 17 V21.5 M2.5 12 H7 M17 12 H21.5', INK, 1.2) +
     circle(12, 12, 1.2, RED, None))


def main():
    os.makedirs(OUT, exist_ok=True)
    for i, (name, (about, body)) in enumerate(ICONS.items()):
        card = 'DCUT-4' if i >= DCUT4_FROM else 'DCUT-3'
        svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n'
               f'  <!-- {name} (card {card}): {about} (Sophicfire\'s own, docs/commands/draw_cut.md) -->\n'
               f'  {body}\n</svg>\n')
        with open(os.path.join(OUT, name + '.svg'), 'w', encoding='utf-8') as fh:
            fh.write(COPYRIGHT_HEADER + svg)
    print(f'{len(ICONS)} icons written to {os.path.normpath(OUT)}')


if __name__ == '__main__':
    main()
