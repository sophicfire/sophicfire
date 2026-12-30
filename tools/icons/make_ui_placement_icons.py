#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Sophicfire's own icons for the UI placement card (docs/commands/ui_placement.md): the Live tab (modifiers, fields,
cloners), the Cloth tab (pattern pieces and seams), File > Export glTF / USD / Live Sync, Edit > Save as Asset, the
Asset Library and Form Language; File > Read Music (card 64B); Style Moves (card 65B); the Tracery tab (card 58E). Writes assets/icons/<id>.svg. Drawn here from simple shapes: ink #17191C outlines,
white and pale grey fills, a red #E8472B accent."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', '..', 'assets', 'icons')
# Card PROV: the copyright and licence lines every icon carries above its <svg> (tools/license/add_copyright.py).
COPYRIGHT_HEADER = '<!-- Copyright (c) 2026 Wendong Wang -->\n<!-- SPDX-License-Identifier: MPL-2.0 -->\n'
INK, RED, WHITE = '#17191C', '#E8472B', '#FFFFFF'
G1, G2, G3, G4 = '#EEF0EE', '#D3D6D2', '#E6E7E2', '#8A8F94'  # light side, dark side, ground, dashes
J = 'stroke-linejoin="round"'


def f(v):
    return f'{v:.2f}'.rstrip('0').rstrip('.')


def poly(pts, fill, stroke=INK, sw=1.1, extra=''):
    d = 'M' + ' L'.join(f'{f(x)} {f(y)}' for x, y in pts) + ' Z'
    s = f' stroke="{stroke}" stroke-width="{f(sw)}" {J}' if stroke else ''
    return f'<path d="{d}" fill="{fill}"{s}{extra}/>'


def box(x, y, s, h, top=WHITE, left=G1, right=G2, stroke=INK, sw=1.1, extra=''):
    # An iso box: (x, y) the centre of its top face, s its half width, h its height.
    t = [(x - s, y), (x, y - s / 2), (x + s, y), (x, y + s / 2)]
    l = [(x - s, y), (x, y + s / 2), (x, y + s / 2 + h), (x - s, y + h)]
    r = [(x, y + s / 2), (x + s, y), (x + s, y + h), (x, y + s / 2 + h)]
    return poly(l, left, stroke, sw, extra) + poly(r, right, stroke, sw, extra) + poly(t, top, stroke, sw, extra)


def slab(x, y, s, fill, stroke=INK, sw=1, t=1.2):
    # A thin iso layer: a rhombus with a little thickness.
    return (poly([(x - s, y), (x, y + s / 2), (x, y + s / 2 + t), (x - s, y + t)], G2, stroke, sw) +
            poly([(x, y + s / 2), (x + s, y), (x + s, y + t), (x, y + s / 2 + t)], G2, stroke, sw) +
            poly([(x - s, y), (x, y - s / 2), (x + s, y), (x, y + s / 2)], fill, stroke, sw))


def line(d, stroke=INK, sw=1.1, extra=''):
    return f'<path d="{d}" fill="none" stroke="{stroke}" stroke-width="{f(sw)}" stroke-linecap="round" {J}{extra}/>'


def plus(x, y, r=2.2, stroke=RED, sw=1.6):
    return line(f'M{f(x - r)} {f(y)} H{f(x + r)} M{f(x)} {f(y - r)} V{f(y + r)}', stroke, sw)


def arrow_head(x, y, dx, dy, size=2.2, fill=RED):
    # A filled triangle pointing along (dx, dy) with its tip at (x, y).
    import math
    n = math.hypot(dx, dy)
    ux, uy = dx / n, dy / n
    bx, by = x - ux * size * 1.3, y - uy * size * 1.3
    return poly([(x, y), (bx - uy * size, by + ux * size), (bx + uy * size, by - ux * size)], fill, None)


def tag(x, y, w, text):
    # A small red label with white letters (a file kind's name, plain text, no logo).
    return (f'<rect x="{f(x)}" y="{f(y)}" width="{f(w)}" height="6.4" rx="1.2" fill="{RED}"/>'
            f'<text x="{f(x + w / 2)}" y="{f(y + 5.1)}" font-family="Helvetica, Arial, sans-serif" font-size="5.2" '
            f'font-weight="bold" text-anchor="middle" fill="{WHITE}">{text}</text>')


def page(x=3.5, y=1.8, w=13, h=17.5, fold=3.6):
    return poly([(x, y), (x + w - fold, y), (x + w, y + fold), (x + w, y + h), (x, y + h)], WHITE, INK, 1.2) + \
        line(f'M{f(x + w - fold)} {f(y)} V{f(y + fold)} H{f(x + w)}', INK, 1)


def grad(gid, inner=RED, outer=WHITE, op_in=0.95):
    return (f'<defs><radialGradient id="{gid}" cx="0.42" cy="0.4" r="0.62">'
            f'<stop offset="0" stop-color="{inner}" stop-opacity="{op_in}"/>'
            f'<stop offset="0.55" stop-color="{inner}" stop-opacity="0.35"/>'
            f'<stop offset="1" stop-color="{outer}" stop-opacity="1"/></radialGradient></defs>')


ICONS = {}

# ---------------------------------------------------------------- Live: modifiers
ICONS['tools.add_modifier'] = (
    'AddModifier: a white box with a stack of three layers at its foot, the top layer red, and a red plus',
    box(9, 6.5, 6, 7.5) +
    slab(16.5, 20.4, 5, G1) + slab(16.5, 18.2, 5, G1) + slab(16.5, 16, 5, RED) +
    plus(20, 4.2))
ICONS['tools.edit_modifiers'] = (
    'EditModifiers: a stack of four layers, the second one lifted out and red, a pencil touching it',
    slab(9, 19.5, 7, G1) + slab(9, 16.5, 7, G1) + slab(11.2, 12.4, 7, RED) + slab(9, 7.5, 7, G1) +
    poly([(18.6, 2.4), (21.6, 5.4), (16.2, 10.8), (13.2, 7.8)], WHITE, INK, 1.1) +
    poly([(13.2, 7.8), (16.2, 10.8), (12, 12)], G2, INK, 1.1))
ICONS['tools.collapse_modifiers'] = (
    'CollapseModifiers: three thin layers above a red arrow pressing them into one solid white slab',
    slab(12, 3.6, 7, G1, sw=0.9, t=0.8) + slab(12, 6.6, 7, G1, sw=0.9, t=0.8) + slab(12, 9.6, 7, G1, sw=0.9, t=0.8) +
    line('M12 12.6 V15', RED, 1.8) + arrow_head(12, 17.4, 0, 1, 2.2) +
    box(12, 18.6, 8, 2.6))
ICONS['tools.make_unique'] = (
    'MakeUnique: two boxes once sharing a base, the dashed link between them cut by a red slash; the right one white and whole',
    box(6, 9, 4.4, 5.6, top=G1, left=G3, right=G2, sw=1, extra=' stroke-dasharray="1.6 1"') +
    box(17.6, 9, 4.4, 5.6) +
    line('M6 19.6 Q11.8 23.2 17.6 19.6', G4, 1, ' stroke-dasharray="1.4 1.1"') +
    line('M10.4 23.2 L13.2 18.4', RED, 1.8))
ICONS['tools.sel_references'] = (
    'SelReferences: three small boxes, all red-outlined as selected, joined by dashed lines to the one base they share',
    poly([(7.5, 20.4), (12, 18.2), (16.5, 20.4), (12, 22.6)], G2, INK, 1) +
    line('M4.5 11.4 L12 19.4 M12 11.4 V19.4 M19.5 11.4 L12 19.4', G4, 0.9, ' stroke-dasharray="1.3 1"') +
    box(4.5, 5.2, 3.2, 3.8, stroke=RED, sw=1.2) + box(12, 3.4, 3.2, 3.8, stroke=RED, sw=1.2) +
    box(19.5, 5.2, 3.2, 3.8, stroke=RED, sw=1.2))

# ---------------------------------------------------------------- Live: fields
ICONS['tools.add_field'] = (
    'AddField: a sphere shading from a red core to white at its rim inside a dashed falloff ring, and a red plus',
    grad('gAddField') +
    '<circle cx="10.5" cy="13" r="9" fill="none" stroke="#8A8F94" stroke-width="0.9" stroke-dasharray="1.6 1.2"/>'
    '<circle cx="10.5" cy="13" r="6.4" fill="url(#gAddField)" stroke="#17191C" stroke-width="1.1"/>' +
    plus(20, 4.2))
ICONS['tools.edit_field'] = (
    'EditField: the red-cored field sphere above a falloff ramp (white to red) with a slider knob on it',
    grad('gEditField') +
    '<defs><linearGradient id="gEditRamp" x1="0" x2="1" y1="0" y2="0"><stop offset="0" stop-color="#FFFFFF"/>'
    '<stop offset="1" stop-color="#E8472B"/></linearGradient></defs>'
    '<circle cx="12" cy="8.6" r="6.6" fill="url(#gEditField)" stroke="#17191C" stroke-width="1.1"/>'
    '<rect x="2.5" y="18" width="19" height="3.2" rx="1.6" fill="url(#gEditRamp)" stroke="#17191C" stroke-width="1"/>'
    '<rect x="13.2" y="16.4" width="3" height="6.4" rx="0.8" fill="#FFFFFF" stroke="#17191C" stroke-width="1.1"/>')

# ---------------------------------------------------------------- Live: cloners
def _cube(x, y, s, top, front=WHITE):
    # A small cube seen from the front and a little above: a square face, a top strip and a side strip.
    d = s * 0.38
    return (poly([(x, y + d), (x + s, y + d), (x + s, y + d + s), (x, y + d + s)], front, INK, 1) +
            poly([(x, y + d), (x + d, y), (x + s + d, y), (x + s, y + d)], top, INK, 1) +
            poly([(x + s, y + d), (x + s + d, y), (x + s + d, y + s), (x + s, y + d + s)], G2, INK, 1))


ICONS['tools.cloner'] = (
    'Cloner: a 3 by 3 grid of small cubes, the source cube at the top left red, the copies white',
    ''.join(_cube(1.6 + c * 7.2, 1.8 + r * 7.2, 4.6, '#F29A86' if (r, c) == (0, 0) else G1, RED if (r, c) == (0, 0) else WHITE)
            for r in range(3) for c in range(3)))
_row = ''
for k, (x, y) in enumerate([(3.6, 16.4), (8.4, 12.6), (13.6, 10.6), (19, 11)]):
    _row += box(x, y, 2.4, 2.8, top=WHITE, sw=0.9)
ICONS['tools.edit_cloner'] = (
    'EditCloner: four small boxes along a dashed curve, a red effector circle pushing the last ones up with an arrow',
    line('M2 21.6 Q9 11 21.6 14.2', G4, 0.9, ' stroke-dasharray="1.4 1"') +
    '<circle cx="15.6" cy="20" r="3.2" fill="#E8472B" fill-opacity="0.22" stroke="#E8472B" stroke-width="1.2"/>' +
    _row +
    line('M15.6 18.6 V15.4', RED, 1.5) + arrow_head(15.6, 13.6, 0, -1, 1.7))
ICONS['tools.bake_cloner'] = (
    'BakeCloner: three dashed clone boxes above a red arrow, below it the same three as solid white boxes on a slab',
    ''.join(box(x, 3.6, 2.6, 2.6, top=G1, left=G3, right=G2, sw=0.8, extra=' stroke-dasharray="1.2 0.8"') for x in (5, 12, 19)) +
    line('M12 9.8 V12', RED, 1.8) + arrow_head(12, 14.2, 0, 1, 2) +
    poly([(1.4, 20.6), (22.6, 20.6), (22.6, 22.4), (1.4, 22.4)], G2, INK, 0.9) +
    ''.join(box(x, 15.4, 2.6, 2.6) for x in (5, 12, 19)))

# ---------------------------------------------------------------- Cloth
_piece = 'M4.2 3.2 L9 3.2 Q12 6.4 15 3.2 L19.8 3.2 L21 9.6 L18 10.4 L18 21 L6 21 L6 10.4 L3 9.6 Z'
_inner = 'M5.6 4.7 L8.5 4.7 Q12 8.2 15.5 4.7 L18.5 4.7 L19.3 8.6 L16.6 9.3 L16.6 19.6 L7.4 19.6 L7.4 9.3 L4.7 8.6 Z'
ICONS['tools.pattern'] = (
    'Pattern: a flat white garment piece (a shirt front) with its seam allowance drawn as a red dashed line inside the edge',
    f'<path d="{_piece}" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2" {J}/>'
    f'<path d="{_inner}" fill="none" stroke="#E8472B" stroke-width="1" stroke-dasharray="1.6 1.1" {J}/>')
ICONS['tools.seam'] = (
    'Seam: the facing edges of two pale pieces with red stitches crossing between them',
    poly([(2, 3), (9.6, 3), (9.6, 21), (2, 21)], G1, INK, 1.2) +
    poly([(14.4, 3), (22, 3), (22, 21), (14.4, 21)], WHITE, INK, 1.2) +
    ''.join(line(f'M8.4 {f(y)} L15.6 {f(y + 2.2)}', RED, 1.3) for y in (4.6, 8.6, 12.6, 16.6)) +
    line('M9.6 3 V21 M14.4 3 V21', INK, 1.6))
ICONS['tools.pattern_segment'] = (
    'PatternSegment: a pale piece whose right edge is red from a white split point upward, with the point a control square',
    poly([(3, 4), (16, 4), (20.5, 12), (18, 21), (5, 21), (3, 12)], G1, INK, 1.2) +
    line('M16 4 L20.5 12 L19.6 15', RED, 2.2) +
    '<rect x="18" y="13.4" width="3.2" height="3.2" fill="#FFFFFF" stroke="#17191C" stroke-width="1.1"/>'
    + line('M6.2 8 H11', G4, 0.9, ' stroke-dasharray="1.3 1"'))
ICONS['tools.arrange_pieces'] = (
    'ArrangePieces: a grey body (a rounded column) with a white piece placed in front and one behind, red arrows bringing them in',
    '<rect x="8.2" y="3.4" width="7.6" height="17.4" rx="3.8" fill="#D3D6D2" stroke="#17191C" stroke-width="1.1"/>' +
    poly([(1.8, 6), (6.8, 7.2), (6.8, 19.4), (1.8, 18.2)], WHITE, INK, 1.1) +
    poly([(17.2, 7.2), (22.2, 6), (22.2, 18.2), (17.2, 19.4)], WHITE, INK, 1.1) +
    line('M4.3 2.2 V3.6', RED, 1.4) + line('M19.7 2.2 V3.6', RED, 1.4) +
    line('M3.2 12.6 H5.2', RED, 1.5) + arrow_head(7.6, 12.6, 1, 0, 1.4) +
    line('M20.8 12.6 H18.8', RED, 1.5) + arrow_head(16.4, 12.6, -1, 0, 1.4))
ICONS['view.pattern_view'] = (
    'PatternView: a window split in two, a flat piece on the left and a white box in 3D on the right, the divider red',
    '<rect x="1.6" y="3.4" width="20.8" height="17.2" rx="1.6" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2"/>' +
    line('M12 3.4 V20.6', RED, 1.5) +
    poly([(3.8, 7.4), (9.8, 7.4), (9.8, 17.4), (3.8, 17.4)], G1, INK, 1) +
    line('M4.9 8.5 H8.7 V16.3 H4.9 Z', RED, 0.7, ' stroke-dasharray="1.1 0.8"') +
    box(17.2, 9.2, 3.6, 4.6, sw=1))

# ---------------------------------------------------------------- File
ICONS['file.export_gltf'] = (
    'ExportGltf: a page holding a white box, a red arrow leaving it to the right, and a red glTF tag',
    page() + box(10, 7.8, 3.8, 4.2, sw=1) +
    line('M17.4 11.6 H20.2', RED, 1.7) + arrow_head(22.8, 11.6, 1, 0, 1.9) +
    tag(2.6, 15.6, 12, 'glTF'))
ICONS['file.export_usd'] = (
    'ExportUsd: a page holding a stack of three layers (a layered scene), a red arrow leaving it, and a red USD tag',
    page() + slab(10, 11.4, 4.4, G1, sw=0.9, t=0.9) + slab(10, 9, 4.4, G1, sw=0.9, t=0.9) + slab(10, 6.6, 4.4, WHITE, sw=0.9, t=0.9) +
    line('M17.4 11.6 H20.2', RED, 1.7) + arrow_head(22.8, 11.6, 1, 0, 1.9) +
    tag(3.2, 15.6, 11, 'USD'))
ICONS['file.live_export'] = (
    'LiveExport (Live Sync): two red arrows looping round a small white box, the model kept in step with another program',
    line('M4.6 9.4 A8 8 0 0 1 18.4 6.2', RED, 1.7) + arrow_head(20.4, 9.2, 0.55, 1, 2.1) +
    line('M19.4 14.6 A8 8 0 0 1 5.6 17.8', RED, 1.7) + arrow_head(3.6, 14.8, -0.55, -1, 2.1) +
    box(12, 9.6, 4.2, 4.6))
ICONS['tools.cloth_sim'] = (
    'ClothSim (card 63B): a white cloth draped over a pale ball, hanging in soft folds, held by a red pin at its top',
    '<circle cx="12" cy="11.6" r="5.6" fill="#D3D6D2" stroke="#17191C" stroke-width="0.9"/>'
    '<path d="M12 4.2 C7.6 4.4 5.2 8 5 12 C4.6 15.4 3.4 18.2 2.4 20.6 L5.8 19.4 L7.4 21.4 L9.6 19.6 L12 21.6 L14.4 19.6 '
    'L16.6 21.4 L18.2 19.4 L21.6 20.6 C20.6 18.2 19.4 15.4 19 12 C18.8 8 16.4 4.4 12 4.2 Z" fill="#FFFFFF" stroke="#17191C" '
    'stroke-width="1.2" stroke-linejoin="round"/>' +
    line('M9.6 12.6 L9.6 19.6 M14.4 12.6 L14.4 19.6 M12 14 V21.6', G4, 0.8) +
    '<circle cx="12" cy="4.4" r="1.6" fill="#E8472B" stroke="#17191C" stroke-width="0.8"/>' +
    line('M12 6 V8.2', RED, 1.2))
ICONS['tools.cloth_bake'] = (
    'ClothBake (card 63C): a soft white cushion set as one piece, its control net drawn in grey, the seam down its middle a thick red crease',
    '<path d="M2.6 15.6 C2.4 9.6 6.2 5.2 12 5 C17.8 5.2 21.6 9.6 21.4 15.6 C18.4 18.6 5.6 18.6 2.6 15.6 Z" fill="#FFFFFF" stroke="#17191C" '
    'stroke-width="1.2" stroke-linejoin="round"/>' +
    line('M6.6 7.6 C5.6 10.6 5.6 14 6.4 17.4 M17.4 7.6 C18.4 10.6 18.4 14 17.6 17.4', G4, 0.8) +
    line('M3 11.6 C8 10.4 16 10.4 21 11.6', G4, 0.8) +
    line('M12 5 C11.2 9 11.2 13.6 12 18.3', RED, 2) +
    poly([(1.6, 19.8), (22.4, 19.8), (22.4, 21.6), (1.6, 21.6)], G2, INK, 0.9))
ICONS['tools.cloth_stretch_map'] = (
    'ClothStretchMap (card 63C): a hanging sheet in a grid of squares, white where it hangs easy, pink to red near the red pin that pulls it',
    ''.join(f'<rect x="{f(3 + 4.6 * i)}" y="{f(4 + 4.6 * j)}" width="4.6" height="4.6" fill="{c}"/>'
            for j, row in enumerate([('#E8472B', '#F29A86', '#FBE3DC', '#FFFFFF'),
                                     ('#F29A86', '#FBE3DC', '#FFFFFF', '#FFFFFF'),
                                     ('#FBE3DC', '#FFFFFF', '#FFFFFF', '#EEF0EE'),
                                     ('#FFFFFF', '#FFFFFF', '#EEF0EE', '#D3D6D2')])
            for i, c in enumerate(row)) +
    line('M7.6 4 V22.4 M12.2 4 V22.4 M16.8 4 V22.4 M3 8.6 H21.4 M3 13.2 H21.4 M3 17.8 H21.4', INK, 0.5) +
    '<rect x="3" y="4" width="18.4" height="18.4" fill="none" stroke="#17191C" stroke-width="1.2"/>' +
    '<circle cx="3.4" cy="3.6" r="1.9" fill="#E8472B" stroke="#17191C" stroke-width="0.8"/>')
ICONS['tools.patterns_out'] = (
    'PatternsOut (card 63C): two flat pattern pieces side by side, each a solid cut line with a grey dashed stitch line inside, '
    'red notches across the edges that meet, a red number on each',
    poly([(1.6, 3.4), (10.6, 2.4), (11, 21.4), (2.4, 21.4)], WHITE, INK, 1.2) +
    line('M3.2 5 L9.2 4.2 L9.5 19.8 L4 19.8 Z', G4, 0.8, ' stroke-dasharray="1.3 0.9"') +
    poly([(13, 2.4), (22.4, 3.4), (21.6, 21.4), (13.4, 21.4)], WHITE, INK, 1.2) +
    line('M14.7 4.2 L20.8 5 L20 19.8 L15 19.8 Z', G4, 0.8, ' stroke-dasharray="1.3 0.9"') +
    line('M9.6 11.8 H11.8 M12.2 11.8 H14.4', RED, 1.6) +
    f'<text x="6.4" y="14.6" font-family="Helvetica, Arial, sans-serif" font-size="6" font-weight="bold" text-anchor="middle" fill="{RED}">1</text>'
    f'<text x="17.6" y="14.6" font-family="Helvetica, Arial, sans-serif" font-size="6" font-weight="bold" text-anchor="middle" fill="{RED}">1</text>')
ICONS['file.read_music'] = (
    'ReadMusic (card 64B): a white card with a five-line staff and two beamed eighth notes, the second note and the beam red',
    '<rect x="1.8" y="2.4" width="20.4" height="19.2" rx="1.6" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2"/>' +
    line('M3.6 7.4 H20.4 M3.6 10 H20.4 M3.6 12.6 H20.4 M3.6 15.2 H20.4 M3.6 17.8 H20.4', G4, 0.8) +
    '<ellipse cx="8.4" cy="16.5" rx="2.2" ry="1.55" transform="rotate(-22 8.4 16.5)" fill="#17191C"/>' +
    line('M10.4 15.9 V6.2', INK, 1.1) +
    '<ellipse cx="15.6" cy="13.9" rx="2.2" ry="1.55" transform="rotate(-22 15.6 13.9)" fill="#E8472B" stroke="#17191C" stroke-width="0.8"/>' +
    line('M17.6 13.3 V4.6', INK, 1.1) +
    poly([(10.4, 5.4), (17.6, 3.8), (17.6, 6.1), (10.4, 7.7)], RED, INK, 0.7))

# ---------------------------------------------------------------- Assets and form languages
ICONS['edit.save_as_asset'] = (
    'SaveAsAsset: a white box with a red down arrow putting it on a shelf, a small red bookmark tag on the shelf',
    box(8.6, 3.4, 4.2, 4.4, sw=1) +
    line('M8.6 13.6 V15.4', RED, 1.7) + arrow_head(8.6, 17.8, 0, 1, 2) +
    poly([(1.6, 19.4), (22.4, 19.4), (22.4, 21.4), (1.6, 21.4)], G2, INK, 1.1) +
    poly([(16, 9.6), (21, 9.6), (21, 17.6), (18.5, 15.6), (16, 17.6)], RED, None))
ICONS['window.asset_library'] = (
    'AssetLibrary: a cabinet of two shelves holding small objects: a box, a ball and a cone above, a red cylinder and a box below',
    '<rect x="1.8" y="1.8" width="20.4" height="20.4" rx="1.4" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2"/>' +
    line('M1.8 11.6 H22.2 M1.8 21.6 H22.2', INK, 1.4) +
    box(6, 6, 2.6, 3.4, sw=0.9) +
    '<circle cx="12.2" cy="8.4" r="2.6" fill="#EEF0EE" stroke="#17191C" stroke-width="0.9"/>' +
    poly([(16.2, 11), (18.6, 4.8), (21, 11)], G2, INK, 0.9) +
    '<path d="M4 15.6 V19.6 A2.5 1 0 0 0 9 19.6 V15.6" fill="#E8472B" stroke="#17191C" stroke-width="0.9"/>'
    '<ellipse cx="6.5" cy="15.6" rx="2.5" ry="1" fill="#F29A86" stroke="#17191C" stroke-width="0.9"/>' +
    box(15.6, 16.2, 3.2, 3, sw=0.9))
ICONS['tools.form_style'] = (
    'FormStyle (Form Language): one block drawn half and half, faceted with sharp chamfers on the left, soft and rounded on the right, a red dashed line between',
    '<path d="M12 2.6 H6.4 L2.4 6.6 V17.4 L6.4 21.4 H12 Z" fill="#D3D6D2" stroke="#17191C" stroke-width="1.2" stroke-linejoin="round"/>'
    + line('M6.4 2.6 V21.4 M2.4 6.6 H6.4 M2.4 17.4 H6.4', INK, 0.7) +
    '<path d="M12 2.6 H15.4 C20 2.6 21.6 5 21.6 9 V15 C21.6 19 20 21.4 15.4 21.4 H12 Z" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2"/>'
    '<path d="M14.6 5.2 C17.6 5.4 18.8 7 18.8 9.6" fill="none" stroke="#D3D6D2" stroke-width="1.4" stroke-linecap="round"/>' +
    line('M12 1.2 V22.8', RED, 1.4, ' stroke-dasharray="2 1.3"'))

# ---------------------------------------------------------------- Knife (docs/commands/knife.md)
ICONS['subd.knife'] = (
    'Knife: a white face seen at a slant, a red dashed cut line across it from edge to edge, a knife blade with a dark '
    'handle coming down onto the line',
    poly([(1.6, 15.4), (11, 10.6), (22.4, 14.6), (13, 20.6)], WHITE, INK, 1.2) +
    line('M11 10.6 L13 20.6', G4, 0.7) +
    line('M5.6 13.4 L17.8 17.4', RED, 1.6, ' stroke-dasharray="1.6 1.9"') +
    '<circle cx="5.6" cy="13.4" r="1.2" fill="#E8472B"/>' +
    '<path d="M17.8 17 L19.6 7.4 L22.6 8.2 C22.4 11.8 20.6 14.8 17.8 17 Z" fill="#EEF0EE" stroke="#17191C" '
    'stroke-width="1" stroke-linejoin="round"/>' +
    line('M18.8 7 L23.4 8.2', INK, 1.3) +
    poly([(19.9, 7.3), (20.9, 1.8), (23.1, 2.4), (22.3, 7.9)], INK, INK, 0.8))
ICONS['subd.knife_project'] = (
    'KnifeProject: a ring of curve above, grey lines dropping from it straight down onto a white face, where the same ring '
    'is a red dashed cut',
    poly([(1.6, 16.4), (11.4, 12), (22.4, 16.4), (12.6, 21.4)], WHITE, INK, 1.2) +
    line('M6.6 7.4 V15.6 M17.4 7.4 V15.6', G4, 0.8, ' stroke-dasharray="1.3 0.9"') +
    '<ellipse cx="12" cy="6.6" rx="5.4" ry="2.4" fill="none" stroke="#17191C" stroke-width="1.4"/>' +
    '<ellipse cx="12" cy="16.6" rx="5.4" ry="2.4" fill="none" stroke="#E8472B" stroke-width="1.6" stroke-dasharray="2 1.1"/>' +
    arrow_head(12, 13.6, 0, 1, 1.6) + line('M12 9.4 V11.4', RED, 1.3))
ICONS['tools.arch_move'] = (
    'ArchMove (Style Moves): a building block with a wall plate pulled out past its corner, a red slit of light cut in its face and a red arrow showing the plate pushed out',
    box(10.4, 8.6, 7.4, 9.6, sw=1.1) +
    poly([(14.6, 9.4), (21.6, 5.9), (21.6, 17.2), (14.6, 20.7)], '#FFFFFF', INK, 1.1) +
    line('M7.2 11.8 V18.6', RED, 1.6) +
    arrow_head(21.4, 3.4, 1, -0.5, 1.6) + line('M17.6 5.3 L20.2 4', RED, 1.2))

ICONS['jewelry.style'] = (
    'JewelryStyle (Jewelry types and styles): a ring band with a faceted stone standing on it, its table red, and beside '
    'it four small squares side by side for comparing (one red: the one picked)',
    '<ellipse cx="9.6" cy="15.4" rx="7" ry="6.4" fill="none" stroke="#17191C" stroke-width="1.5"/>'
    '<ellipse cx="9.6" cy="15.6" rx="5.3" ry="4.8" fill="none" stroke="#D3D6D2" stroke-width="1"/>' +
    poly([(5.4, 7.6), (13.8, 7.6), (9.6, 12.2)], G2, INK, 1.1) +
    poly([(5.4, 7.6), (7.6, 4.4), (11.6, 4.4), (13.8, 7.6)], WHITE, INK, 1.1) +
    line('M7.6 4.4 L9.6 7.6 L11.6 4.4', INK, 0.6) +
    line('M7.9 4.4 H11.3', RED, 1.4) +
    poly([(16.2, 1.6), (19.2, 1.6), (19.2, 4.6), (16.2, 4.6)], WHITE, INK, 0.9) +
    poly([(19.9, 1.6), (22.9, 1.6), (22.9, 4.6), (19.9, 4.6)], RED, INK, 0.9) +
    poly([(16.2, 5.3), (19.2, 5.3), (19.2, 8.3), (16.2, 8.3)], WHITE, INK, 0.9) +
    poly([(19.9, 5.3), (22.9, 5.3), (22.9, 8.3), (19.9, 8.3)], G2, INK, 0.9))

# ---------------------------------------------------------------- card 66S-1: the scale-free tools
def _disc(x, y, r, fill=WHITE, sw=1.0):
    return f'<circle cx="{f(x)}" cy="{f(y)}" r="{f(r)}" fill="{fill}" stroke="{INK}" stroke-width="{f(sw)}"/>'


ICONS['tools.place_along'] = (
    'PlaceAlong: an S curve with round pieces set along it, growing from small to large, the largest red',
    line('M2.4 19.6 C7 19.6 7.4 12 12 12 C16.6 12 17 4.4 21.6 4.4', G4, 1.2) +
    _disc(3.8, 19.2, 1.3) + _disc(7.6, 16.6, 1.7) + _disc(11.8, 12.1, 2.1) + _disc(16.4, 8.6, 2.5) +
    _disc(20.2, 4.9, 2.6, RED))
ICONS['tools.pack'] = (
    'Pack: a pale grey patch of surface with round pieces packed over it in rows (hexagonal), one of them red',
    '<rect x="1.8" y="2.6" width="20.4" height="18.8" rx="4" fill="#EEF0EE" stroke="#17191C" stroke-width="1.2"/>' +
    ''.join(_disc(5.6 + 4.3 * i + (2.15 if j % 2 else 0), 6.6 + 3.7 * j, 1.75, RED if (i, j) == (2, 1) else WHITE, 0.9)
            for j in range(4) for i in range(4 - (j % 2))))
ICONS['tools.hold'] = (
    'Hold: a white square piece seen from above held by four prongs at its corners, the prong heads red, posts going down',
    line('M5 7 V20 M19 7 V20', INK, 1.4) +
    poly([(6, 5), (18, 5), (18, 17), (6, 17)], WHITE, INK, 1.2) +
    line('M9 9 L15 13 M15 9 L9 13', G2, 0.9) +
    _disc(6, 5, 2.1, RED) + _disc(18, 5, 2.1, RED) + _disc(6, 17, 2.1, RED) + _disc(18, 17, 2.1, RED))
ICONS['tools.cut_for'] = (
    'CutFor: a white piece above a grey slab with its opening cut, the opening a little larger than the piece (the clearance, a red dashed outline), a red arrow down',
    poly([(1.8, 15.4), (13, 10), (22.2, 14.2), (11, 19.6)], G2, INK, 1.1) +
    poly([(1.8, 15.4), (11, 19.6), (11, 21.8), (1.8, 17.6)], G1, INK, 1.1) +
    poly([(11, 19.6), (22.2, 14.2), (22.2, 16.4), (11, 21.8)], '#C4C7C2', INK, 1.1) +
    poly([(7.4, 14.9), (12.6, 12.4), (16.6, 14.3), (11.4, 16.8)], WHITE, RED, 1.1, ' stroke-dasharray="1.4 1"') +
    poly([(9, 6.2), (12.6, 4.4), (15.4, 5.8), (11.8, 7.6)], WHITE, INK, 1.1) +
    poly([(9, 6.2), (11.8, 7.6), (11.8, 9.4), (9, 8)], G1, INK, 1.1) +
    poly([(11.8, 7.6), (15.4, 5.8), (15.4, 7.6), (11.8, 9.4)], G2, INK, 1.1) +
    line('M18.6 4 V9.6', RED, 1.3) + arrow_head(18.6, 11.6, 0, 1, 1.5))
ICONS['tools.scale_keep'] = (
    'ScaleKeep: a small house and the same house twice as wide, both with the same small red door (the door keeps its size)',
    poly([(1.6, 21), (1.6, 14), (5, 10.6), (8.4, 14), (8.4, 21)], WHITE, INK, 1.1) +
    poly([(4.1, 21), (4.1, 17.4), (5.9, 17.4), (5.9, 21)], RED, None) +
    poly([(10.4, 21), (10.4, 11), (16.4, 5), (22.4, 11), (22.4, 21)], WHITE, INK, 1.1) +
    poly([(15.5, 21), (15.5, 17.4), (17.3, 17.4), (17.3, 21)], RED, None) +
    line('M1 21.6 H23', INK, 1.1) + line('M7.4 6.6 L11.6 4.6', G4, 1.1) + arrow_head(13.2, 3.8, 1, -0.48, 1.3, G4))
ICONS['tools.scale_to'] = (
    'ScaleTo: a white cube grown out to a dashed larger outline, a red target mark on the outline\'s far corner',
    box(8.6, 11.6, 5.4, 5.8) +
    poly([(2.4, 9), (12.4, 4), (22.4, 9), (22.4, 18.4), (12.4, 23.4), (2.4, 18.4)], 'none', G4, 1, ' stroke-dasharray="1.6 1.2"') +
    f'<circle cx="19.8" cy="5.4" r="3.1" fill="{WHITE}" stroke="{RED}" stroke-width="1.3"/>' +
    f'<circle cx="19.8" cy="5.4" r="1.1" fill="{RED}"/>')
ICONS['tools.balance'] = (
    'Balance: a leaning block standing on the ground, its centre of mass a red dot with a red plumb line falling inside its foot (marked grey on the ground)',
    line('M1.4 21 H22.6', INK, 1.2) + line('M6 21 H14', G4, 2.6) +
    poly([(6, 21), (14, 21), (19.4, 5.6), (11.4, 5.6)], WHITE, INK, 1.2) +
    line('M12.7 13.2 V20.4', RED, 1.2, ' stroke-dasharray="1.4 1"') +
    f'<circle cx="12.7" cy="13.2" r="1.9" fill="{RED}" stroke="{INK}" stroke-width="0.8"/>')

# ---------------------------------------------------------------- card 66B: a whole piece in one step
ICONS['jewelry.piece'] = (
    'JewelryPiece (a whole piece in one step): a ring seen through the finger, its band, a basket and a faceted stone on '
    'top, and a red bracket beside it spanning band to stone (the piece made at once, every part following its size)',
    '<ellipse cx="10" cy="15.6" rx="6.6" ry="6.2" fill="none" stroke="#17191C" stroke-width="1.6"/>' +
    line('M7.6 9.6 L9 7.2 M12.4 9.6 L11 7.2', INK, 1.0) +
    poly([(5.8, 6.4), (14.2, 6.4), (10, 10.6)], G2, INK, 1.0) +
    poly([(5.8, 6.4), (7.8, 3.2), (12.2, 3.2), (14.2, 6.4)], WHITE, INK, 1.0) +
    line('M8.1 3.2 H11.9', RED, 1.4) +
    line('M19.4 3 H21.4 V21.8 H19.4', RED, 1.4))
# ---------------------------------------------------------------- card 66S-2: decoration and joints
def _egg(x, y, rx, ry, fill=WHITE, sw=0.9):
    return f'<ellipse cx="{f(x)}" cy="{f(y)}" rx="{f(rx)}" ry="{f(ry)}" fill="{fill}" stroke="{INK}" stroke-width="{f(sw)}"/>'


ICONS['tools.ornament'] = (
    'Ornament: a band along a gentle curve with eggs and darts repeated along it, the darts red',
    line('M1.8 17.6 Q12 6.4 22.2 17.6', G4, 1.1) + line('M1.8 20.8 Q12 9.6 22.2 20.8', G4, 1.1) +
    _egg(4.6, 16.6, 1.3, 1.8) + _egg(9.1, 12.9, 1.3, 1.8) + _egg(14.9, 12.9, 1.3, 1.8) + _egg(19.4, 16.6, 1.3, 1.8) +
    poly([(6.9, 13.2), (7.5, 15.6), (6.3, 15.6)], RED, None) + poly([(12, 10.8), (12.6, 13.4), (11.4, 13.4)], RED, None) +
    poly([(17.1, 13.2), (17.7, 15.6), (16.5, 15.6)], RED, None))
ICONS['tools.relief'] = (
    'Relief: a white slab seen from above at an angle, red waves standing out on its top face',
    poly([(1.8, 13), (12, 7.6), (22.2, 13), (12, 18.4)], WHITE, INK, 1.1) +
    poly([(1.8, 13), (12, 18.4), (12, 21), (1.8, 15.6)], G1, INK, 1.1) +
    poly([(12, 18.4), (22.2, 13), (22.2, 15.6), (12, 21)], G2, INK, 1.1) +
    line('M5.6 12.2 Q8 9.6 10.2 11.4 T14.8 10.6', RED, 1.2) + line('M7.4 14.6 Q9.8 12 12 13.8 T16.6 13', RED, 1.2) +
    line('M9.2 17 Q11.6 14.4 13.8 16.2 T18.4 15.4', RED, 1.2))


def _hexagon(x, y, r, stroke=INK, fill=WHITE, sw=0.9):
    import math
    pts = [(x + r * math.cos(math.pi / 6 + k * math.pi / 3), y + r * math.sin(math.pi / 6 + k * math.pi / 3)) for k in range(6)]
    return poly(pts, fill, stroke, sw)


ICONS['tools.lattice'] = (
    'Lattice: a grey panel with rounded corners opened up by hexagonal cells in rows, one cell outlined red',
    '<rect x="1.6" y="2.6" width="20.8" height="18.8" rx="3" fill="#D3D6D2" stroke="#17191C" stroke-width="1.2"/>' +
    ''.join(_hexagon(5.4 + 4.4 * i + (2.2 if j % 2 else 0), 6.6 + 3.8 * j, 1.75, RED if (i, j) == (1, 1) else INK, WHITE, 1.1 if (i, j) == (1, 1) else 0.9)
            for j in range(4) for i in range(4 - (j % 2))))
ICONS['tools.text_on'] = (
    'TextOn: a curved band (part of a ring) with a raised red letter A standing on its face, following the curve',
    line('M2 8.4 Q12 3.2 22 8.4', INK, 1.2) + line('M2 18.6 Q12 13.4 22 18.6', INK, 1.2) +
    line('M2 8.4 V18.6 M22 8.4 V18.6', INK, 1.2) +
    poly([(2, 8.4), (12, 5.8), (22, 8.4), (22, 18.6), (12, 16), (2, 18.6)], G1, None) +
    line('M2 8.4 Q12 3.2 22 8.4 M2 18.6 Q12 13.4 22 18.6 M2 8.4 V18.6 M22 8.4 V18.6', INK, 1.2) +
    line('M8.6 15.2 L12 6.8 L15.4 15.2 M10 11.8 H14', RED, 1.8))
ICONS['tools.dome'] = (
    'Dome: a white dome raised on a grey ellipse, its profile a red dashed half-arc, a red dot at the top',
    '<ellipse cx="12" cy="18.2" rx="9.6" ry="3" fill="#D3D6D2" stroke="#17191C" stroke-width="1.1"/>' +
    '<path d="M2.4 18.2 C2.4 9.4 6.6 4.6 12 4.6 C17.4 4.6 21.6 9.4 21.6 18.2 C21.6 19.8 17.4 21.2 12 21.2 C6.6 21.2 2.4 19.8 2.4 18.2 Z" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2" stroke-linejoin="round"/>' +
    line('M12 18.2 V4.6', G4, 0.9, ' stroke-dasharray="1.2 1"') +
    line('M12 4.6 C17.4 4.6 21.6 9.4 21.6 18.2', RED, 1.2, ' stroke-dasharray="1.6 1"') +
    f'<circle cx="12" cy="4.6" r="1.4" fill="{RED}" stroke="{INK}" stroke-width="0.7"/>')
ICONS['tools.hinge'] = (
    'Hinge: seen along its pin, a white leaf lying flat to the left and a grey leaf turned up to the right, both from one round knuckle, the pin a red dot, a red arc for the open angle',
    poly([(1.6, 17.4), (10.4, 17.4), (10.4, 20.6), (1.6, 20.6)], WHITE, INK, 1.1) +
    poly([(13.4, 16.6), (19.8, 6.2), (22.4, 7.8), (16, 18.2)], G2, INK, 1.1) +
    line('M7.6 17 A6 6 0 0 1 10.2 11.6', RED, 1.2, ' stroke-dasharray="1.4 1"') +
    '<circle cx="12.6" cy="18.4" r="3.4" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2"/>' +
    f'<circle cx="12.6" cy="18.4" r="1.3" fill="{RED}"/>')
ICONS['tools.make_ready'] = (
    'MakeReady (card 66E): a casting tree, a white trunk standing on a grey button, four small rings each on a sprue '
    'rising from it at an angle, the top right ring red (the piece made ready)',
    poly([(5.6, 21.8), (18.4, 21.8), (13.8, 18.2), (10.2, 18.2)], G2, INK, 1.1) +
    poly([(10.9, 3.4), (13.1, 3.4), (13.1, 18.4), (10.9, 18.4)], WHITE, INK, 1.1) +
    line('M10.9 15.4 L7.2 11.8', INK, 1.1) + line('M13.1 15.4 L16.8 11.8', INK, 1.1) +
    line('M10.9 9.4 L7.2 5.8', INK, 1.1) + line('M13.1 9.4 L16.8 5.8', INK, 1.1) +
    '<circle cx="5.4" cy="10.2" r="2.3" fill="#FFFFFF" stroke="#17191C" stroke-width="1.1"/>' +
    '<circle cx="18.6" cy="10.2" r="2.3" fill="#FFFFFF" stroke="#17191C" stroke-width="1.1"/>' +
    '<circle cx="5.4" cy="4.2" r="2.3" fill="#FFFFFF" stroke="#17191C" stroke-width="1.1"/>' +
    f'<circle cx="18.6" cy="4.2" r="2.3" fill="#FFFFFF" stroke="{RED}" stroke-width="1.5"/>')
# ---------------------------------------------------------------- card 66F: chains, clasps and lettering
ICONS['jewelry.chain'] = (
    'Chain: four links running up a diagonal, flat and edge-on in turn (white ovals and grey bars through them), the last one red',
    '<ellipse cx="5.2" cy="18.8" rx="4" ry="2.4" transform="rotate(-40 5.2 18.8)" fill="#FFFFFF" stroke="#17191C" stroke-width="1.3"/>' +
    line('M6.2 17.6 L11.4 13.2', INK, 3.2) + line('M6.2 17.6 L11.4 13.2', G2, 1.4) +
    '<ellipse cx="13.6" cy="11.2" rx="4" ry="2.4" transform="rotate(-40 13.6 11.2)" fill="#FFFFFF" stroke="#17191C" stroke-width="1.3"/>' +
    line('M14.6 10 L19.8 5.6', RED, 3.2) + line('M14.6 10 L19.8 5.6', '#FFFFFF', 1.2))
ICONS['jewelry.clasp'] = (
    'Clasp: a lobster clasp, its claw a white teardrop open on one side, the gate across the opening red, a small ring at its foot',
    '<circle cx="5.2" cy="19.2" r="2.2" fill="none" stroke="#17191C" stroke-width="1.2"/>' +
    '<path d="M8.4 16.2 C3.6 11.8 6.4 2.8 13.6 2.6 C20.6 2.6 22.4 10.4 18.2 13.2" fill="none" stroke="#17191C" stroke-width="2.6" stroke-linecap="round"/>' +
    '<path d="M8.4 16.2 C3.6 11.8 6.4 2.8 13.6 2.6 C20.6 2.6 22.4 10.4 18.2 13.2" fill="none" stroke="#FFFFFF" stroke-width="1"/>' +
    line('M8.4 16.2 Q13.6 15.4 17.6 13.6', RED, 1.6) +
    f'<circle cx="11.2" cy="16.6" r="1.1" fill="{RED}"/>')
ICONS['jewelry.name_pendant'] = (
    'Name pendant: a line of joined handwriting (loops and humps) in ink, a small red loop at each end for the chain',
    '<circle cx="2.6" cy="13.2" r="1.6" fill="none" stroke="#E8472B" stroke-width="1.2"/>' +
    '<circle cx="21.4" cy="13.2" r="1.6" fill="none" stroke="#E8472B" stroke-width="1.2"/>' +
    line('M4.2 13.4 C6 13 6.4 9 8.4 9.2 C10.4 9.4 9.2 15.6 7.2 15 C5.8 14.4 8 11.2 10.4 13.6 '
         'C11.6 14.8 12.2 9.4 13.2 9.4 C14.4 9.4 13.6 15 14.8 15 C16 15 16.2 9.4 17.4 9.4 C18.6 9.4 18 14.6 19.8 13.4', INK, 1.5))
ICONS['jewelry.name_ring'] = (
    'Name ring: a band seen at an angle, its inside face grey, red letters written along the inside',
    '<ellipse cx="12" cy="12" rx="10" ry="6.4" fill="#FFFFFF" stroke="#17191C" stroke-width="1.3"/>' +
    '<ellipse cx="12" cy="13.4" rx="7.4" ry="4.2" fill="#D3D6D2" stroke="#17191C" stroke-width="1.1"/>' +
    line('M7.4 13.6 L8.4 11.2 L9.4 13.6 M10.6 11.2 V13.6 H12 M13.2 11.2 L14 13.6 L14.8 11.2 M16 11.2 V13.6', RED, 1.1))

# ---------------------------------------------------------------- card 67A: vehicle packages
ICONS['tools.vehicle'] = (
    'Vehicle package: a car seen from the side as its package, a white body outline with a light grey glass envelope on it, '
    'two wheels on a ground line, a red person sitting at a red hip point',
    line('M1.5 19.6 H22.5', G2, 1.1) +
    poly([(2, 15.6), (2.4, 12.2), (7.2, 11.2), (9.6, 7.4), (16.4, 7.4), (19.4, 11.2), (22, 11.8), (22, 15.6)], WHITE) +
    poly([(8.4, 11.2), (10.2, 8.4), (15.8, 8.4), (18, 11.2)], G1, INK, 0.9) +
    '<circle cx="6.4" cy="16.4" r="2.9" fill="#FFFFFF" stroke="#17191C" stroke-width="1.3"/>' +
    '<circle cx="17.6" cy="16.4" r="2.9" fill="#FFFFFF" stroke="#17191C" stroke-width="1.3"/>' +
    line('M12.6 12.4 L11.6 9.2 M12.6 12.4 L15.4 12.6 L15.8 14.4', RED, 1.5) +
    f'<circle cx="12.6" cy="12.4" r="1" fill="{RED}"/>')

# ---------------------------------------------------------------- card 67C: vehicle parts
ICONS['tools.vehicle_part'] = (
    'Vehicle part: a wheel seen from its side, a grey tyre round a white rim with five spokes and a hub, and a red lamp '
    'band set on a face line above it',
    line('M2 5.2 H22', G2, 1.1) +
    '<rect x="13.2" y="3.6" width="7.4" height="2.8" rx="1.4" fill="#E8472B" stroke="#17191C" stroke-width="0.9"/>' +
    '<circle cx="10" cy="14.2" r="7.6" fill="#D3D6D2" stroke="#17191C" stroke-width="1.3"/>' +
    '<circle cx="10" cy="14.2" r="4.6" fill="#FFFFFF" stroke="#17191C" stroke-width="1"/>' +
    line('M10 14.2 L10 9.8 M10 14.2 L14.2 12.8 M10 14.2 L12.6 17.8 M10 14.2 L7.4 17.8 M10 14.2 L5.8 12.8', INK, 1.1) +
    f'<circle cx="10" cy="14.2" r="1.2" fill="{RED}" stroke="#17191C" stroke-width="0.6"/>')

# ---------------------------------------------------------------- card 67D: vehicle form languages
ICONS['tools.vehicle_style'] = (
    'Vehicle form language: a low car body drawn as one wedge line, rising from a sharp nose on the right to a high cut '
    'tail on the left, two dark wheels under it, and a red fin-like stroke at the tail: the same car reshaped by a style',
    '<path d="M2.4 9.6 L21.6 13.2 L21 15.6 L2.6 15.6 Z" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2" stroke-linejoin="round"/>' +
    '<path d="M8.2 10.7 L12.4 8.6 L16.6 12.3" fill="none" stroke="#17191C" stroke-width="1" stroke-linejoin="round"/>' +
    f'<path d="M2.6 9.8 L4.4 5.2 L6.2 10.1" fill="{RED}" stroke="#17191C" stroke-width="0.8" stroke-linejoin="round"/>' +
    '<circle cx="6.6" cy="16.6" r="2.4" fill="#3A3D42" stroke="#17191C" stroke-width="0.9"/>' +
    '<circle cx="17.2" cy="16.6" r="2.4" fill="#3A3D42" stroke="#17191C" stroke-width="0.9"/>' +
    line('M3.2 19.8 H21', G2, 1.1))


ICONS['tools.vehicle_design'] = (
    'Vehicle window: two small car profiles side by side in a frame (two languages compared on one vehicle) above a '
    'slider with a red knob (a proportion dragged)',
    '<rect x="1.8" y="2.6" width="20.4" height="18.8" rx="2" fill="#FFFFFF" stroke="#17191C" stroke-width="1.1"/>' +
    '<path d="M3.4 11 L5.2 8.4 H8.2 L10.2 10.4 L10.6 12.2 H3.4 Z" fill="#FFFFFF" stroke="#17191C" stroke-width="0.9" stroke-linejoin="round"/>' +
    '<path d="M13.2 12.2 L13.6 10.2 L20.6 8.4 L20.6 12.2 Z" fill="#FFFFFF" stroke="#17191C" stroke-width="0.9" stroke-linejoin="round"/>' +
    '<circle cx="5" cy="12.6" r="1.1" fill="#3A3D42"/><circle cx="9" cy="12.6" r="1.1" fill="#3A3D42"/>' +
    '<circle cx="14.8" cy="12.6" r="1.1" fill="#3A3D42"/><circle cx="19" cy="12.6" r="1.1" fill="#3A3D42"/>' +
    line('M12 4.6 V14.4', G2, 0.9) +
    line('M4 17.8 H20', '#17191C', 1.1) +
    f'<circle cx="14.2" cy="17.8" r="1.7" fill="{RED}" stroke="#17191C" stroke-width="0.8"/>')


# ---------------------------------------------------------------- card I3D: Image to 3D
ICONS['tools.image_to_3d'] = (
    'Image to 3D (card I3D): a small photo at the bottom left (a grey hill and a sun in a white frame), a red arrow '
    'curving up from it to a white solid block at the top right: one picture made into a 3D object',
    '<rect x="1.8" y="11.6" width="10.6" height="9" rx="1.1" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2"/>' +
    poly([(3.2, 19.2), (6.2, 15.2), (8.2, 17.4), (9.4, 16.2), (11, 19.2)], G2, INK, 0.8) +
    f'<circle cx="9.2" cy="14.1" r="1.1" fill="{G2}" stroke="#17191C" stroke-width="0.7"/>' +
    line('M5.4 10.2 C5.4 6.6 7.4 4.9 10.4 4.9', RED, 1.7) + arrow_head(12.9, 4.9, 1, 0, 1.9) +
    box(18, 5.2, 4.3, 5.2, sw=1.1))


# ---------------------------------------------------------------- card 58E: the Tracery tab (tracery, arches, volute, moulding)
def foils(cx, cy, r, n, d, sw=1.1, fill=WHITE, stroke=INK, rot=0.0):
    # n foils (circles of radius r, d from the centre) drawn as one outline: the circles stroked, then filled over.
    import math
    cs = [(cx + d * math.cos(rot + 2 * math.pi * k / n), cy + d * math.sin(rot + 2 * math.pi * k / n)) for k in range(n)]
    out = ''.join(f'<circle cx="{f(x)}" cy="{f(y)}" r="{f(r)}" fill="{fill}" stroke="{stroke}" stroke-width="{f(sw * 2)}"/>' for x, y in cs)
    out += ''.join(f'<circle cx="{f(x)}" cy="{f(y)}" r="{f(r)}" fill="{fill}"/>' for x, y in cs)
    return out


ICONS['curve.tracery'] = (
    'Tracery (card 58E): a white ring with a quatrefoil inside, its four foils one outline, a red dot at the centre where '
    'the compass stood',
    f'<circle cx="12" cy="12" r="10" fill="{G2}" stroke="{INK}" stroke-width="1.2"/>' + foils(12, 12, 3.7, 4, 3.9, 0.6) +
    f'<circle cx="12" cy="12" r="1.3" fill="{RED}" stroke="{INK}" stroke-width="0.6"/>')

ICONS['curve.tracery_field'] = (
    'Tracery Field (card 58E): one trefoil cell repeated four times in a grid, the first drawn red: a cell repeated by a '
    'symmetry',
    f'<rect x="1.8" y="1.8" width="20.4" height="20.4" rx="1" fill="{G1}" stroke="{INK}" stroke-width="1.1"/>' +
    line('M12 2 V22 M2 12 H22', G4, 0.8, ' stroke-dasharray="1.2 1"') +
    foils(6.9, 6.9, 2.1, 3, 2.1, 0.5, WHITE, RED, -1.5708) + foils(17.1, 6.9, 2.1, 3, 2.1, 0.5) +
    foils(6.9, 17.1, 2.1, 3, 2.1, 0.5) + foils(17.1, 17.1, 2.1, 3, 2.1, 0.5))

ICONS['curve.tracery_map'] = (
    'Tracery Map (card 58E): a grey curved sheet with a row of small white rings following its curve, a red arrow putting '
    'them on it',
    poly([(2, 15.5), (7, 12.4), (12, 11.4), (17, 12.4), (22, 15.5), (22, 20.4), (17, 17.3), (12, 16.3), (7, 17.3), (2, 20.4)], G2, INK, 1.1) +
    ''.join(f'<circle cx="{f(x)}" cy="{f(y)}" r="1.5" fill="{WHITE}" stroke="{INK}" stroke-width="0.8"/>'
            for x, y in [(5.2, 16.4), (9.4, 14.6), (14.6, 14.6), (18.8, 16.4)]) +
    line('M12 2.6 V8.4', RED, 1.6) + arrow_head(12, 10.2, 0, 1, 1.8))

ICONS['curve.tracery_solid'] = (
    'Tracery Solid (card 58E): a quatrefoil grown into a thick piece, its grey side below the white face and a red edge '
    'along the front: a design made a solid',
    foils(12, 13.8, 3.6, 4, 3.6, 0.6, G2) + foils(12, 11.2, 3.6, 4, 3.6, 0.6) +
    line('M4.8 11.2 V13.8 M19.2 11.2 V13.8', INK, 1.1) +
    line('M8.4 17.2 C10 19.2 14 19.2 15.6 17.2', RED, 1.4) +
    f'<circle cx="12" cy="11.2" r="1.1" fill="{G2}" stroke="{INK}" stroke-width="0.6"/>')

ICONS['curve.tracery_drawing'] = (
    'Tracery Drawing (card 58E): the construction on a sheet: two grey dashed compass circles crossing, the pointed arc '
    'they make drawn in ink, a red compass point on its centre',
    f'<rect x="1.8" y="1.6" width="20.4" height="21" rx="1" fill="{WHITE}" stroke="{INK}" stroke-width="1.1"/>' +
    f'<circle cx="9" cy="15.6" r="6" fill="none" stroke="{G4}" stroke-width="0.8" stroke-dasharray="1.2 1"/>' +
    f'<circle cx="15" cy="15.6" r="6" fill="none" stroke="{G4}" stroke-width="0.8" stroke-dasharray="1.2 1"/>' +
    line('M4.6 15.6 H19.4', INK, 0.9) +
    line('M9 15.6 A6 6 0 0 1 12 10.4 A6 6 0 0 1 15 15.6', INK, 1.5) +
    f'<circle cx="15" cy="15.6" r="1.2" fill="{RED}" stroke="{INK}" stroke-width="0.6"/>' +
    line('M15 15.6 L12 10.4', RED, 0.9))

ICONS['curve.arch'] = (
    'Arch (card 58E): a white pointed arch on two grey jambs, its two arcs meeting in a point at the top, their centres '
    'red dots on the dashed springing line',
    f'<path d="M4 21.4 V12 A9.76 9.76 0 0 1 12 2.4 A9.76 9.76 0 0 1 20 12 V21.4 H16 V12 A5.92 5.92 0 0 0 12 6.4 '
    f'A5.92 5.92 0 0 0 8 12 V21.4 Z" fill="{WHITE}" stroke="{INK}" stroke-width="1.2" {J}/>' +
    poly([(4, 12), (8, 12), (8, 21.4), (4, 21.4)], G2, INK, 1.1) + poly([(16, 12), (20, 12), (20, 21.4), (16, 21.4)], G2, INK, 1.1) +
    line('M1.6 12 H22.4', G4, 0.8, ' stroke-dasharray="1.2 1"') +
    f'<circle cx="10.24" cy="12" r="1.1" fill="{RED}"/><circle cx="13.76" cy="12" r="1.1" fill="{RED}"/>')

ICONS['curve.volute'] = (
    'Volute (card 58E): a scroll of quarter arcs winding in, each smaller, into a red eye',
    f'<circle cx="12" cy="12" r="10" fill="{G1}" stroke="{G2}" stroke-width="0.8"/>' +
    line('M12 2.6 A9.4 9.4 0 0 1 21.4 12 A8.2 8.2 0 0 1 13.2 20.2 A7 7 0 0 1 6.2 13.2 A5.8 5.8 0 0 1 12 7.4 '
         'A4.6 4.6 0 0 1 16.6 12 A3.4 3.4 0 0 1 13.2 15.4 A2.2 2.2 0 0 1 11 13.2', INK, 1.4) +
    f'<circle cx="12.6" cy="12.6" r="1.5" fill="{RED}" stroke="{INK}" stroke-width="0.6"/>')

ICONS['curve.moulding'] = (
    'Moulding (card 58E): a white bar seen at an angle, its end a stepped and curved section with a red ogee member, '
    'swept back along a grey dashed path',
    poly([(3, 9), (14, 3.4), (21.4, 3.4), (10.4, 9)], G1, INK, 1.0) +
    poly([(10.4, 9), (21.4, 3.4), (21.4, 14.6), (10.4, 20.2)], G2, INK, 1.0) +
    f'<path d="M3 9 H10.4 V11 C8 11 8.4 14.2 6 14.2 C6 16 10.4 15.6 10.4 18 V20.2 H3 Z" fill="{WHITE}" stroke="{INK}" stroke-width="1.1" {J}/>' +
    line('M10.4 11 C8 11 8.4 14.2 6 14.2 C6 16 10.4 15.6 10.4 18', RED, 1.4) +
    line('M3 22 L22 12.4', G4, 0.8, ' stroke-dasharray="1.2 1"'))


# ---------------------------------------------------------------- card THREE-RENDER: the render window
ICONS['render.render_window'] = (
    'Render Window (card THREE-RENDER): a window (a frame with a dark title bar) holding a white solid block standing on a '
    'grey ground, a red sun at the top right shining on it: the model in a lit scene',
    '<rect x="1.6" y="2.6" width="20.8" height="18.8" rx="1.6" fill="#FFFFFF" stroke="#17191C" stroke-width="1.2"/>' +
    '<path d="M1.6 4.2 A1.6 1.6 0 0 1 3.2 2.6 L20.8 2.6 A1.6 1.6 0 0 1 22.4 4.2 L22.4 5.8 L1.6 5.8 Z" fill="#17191C"/>' +
    poly([(3.2, 17.6), (11.2, 14.2), (20.8, 17.6), (11.2, 20.4)], G3, INK, 0.8) +
    box(10.2, 11.2, 4.4, 5.2, sw=1.1) +
    f'<circle cx="18.2" cy="9.6" r="1.9" fill="{RED}"/>' +
    line('M18.2 6.7 L18.2 7.1 M21.1 9.6 L20.7 9.6 M15.3 9.6 L15.7 9.6 M20.25 7.55 L20 7.8 M16.15 7.55 L16.4 7.8', RED, 0.9))


# ---------------------------------------------------------------- card SHOW-BOARD: the presentation's storyboard
ICONS['render.presentation_board'] = (
    'Presentation Board (card SHOW-BOARD): a white sheet with four picture frames in two rows, each with a line of text '
    'under it, the first one red: a presentation laid out as a storyboard',
    f'<rect x="1.6" y="2.6" width="20.8" height="18.8" rx="1.6" fill="{WHITE}" stroke="{INK}" stroke-width="1.2"/>' +
    ''.join(f'<rect x="{x}" y="{y}" width="7.4" height="4.6" fill="{RED if (x, y) == (4, 5) else G2}" stroke="{INK}" stroke-width="0.9"/>' +
            line(f'M{x} {y + 6.6} H{x + 5.4}', INK, 0.9) for y in (5, 13) for x in (4, 12.8)))


def main():
    for cid, (desc, body) in ICONS.items():
        svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n'
               f'  <!-- {desc} (Sophicfire\'s own, docs/commands/ui_placement.md) -->\n  {body}\n</svg>\n')
        with open(os.path.join(OUT, cid + '.svg'), 'w', encoding='utf-8') as fh:
            fh.write(COPYRIGHT_HEADER + svg)
    print(len(ICONS), 'icons written')


if __name__ == '__main__':
    main()
