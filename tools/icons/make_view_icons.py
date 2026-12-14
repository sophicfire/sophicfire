#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""DNURBS's own icons for the view commands (docs/commands/view_navigation.md, item 7) and NamedCPlane. Writes
assets/icons/<id>.svg."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', '..', 'assets', 'icons')
# Card PROV: the copyright and licence lines every icon carries above its <svg> (tools/license/add_copyright.py).
COPYRIGHT_HEADER = '<!-- Copyright (c) 2026 Wendong Wang -->\n<!-- SPDX-License-Identifier: MPL-2.0 -->\n'
INK, BLUE = '#2B2F36', '#1F6FEB'

def lens(cx=10, cy=10, r=6):
    return (f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="none" stroke="{INK}" stroke-width="1.6"/>'
            f'<path d="M{cx + r * 0.72:.1f} {cy + r * 0.72:.1f} L{cx + r * 0.72 + 6:.1f} {cy + r * 0.72 + 6:.1f}" stroke="{INK}" stroke-width="2.4" stroke-linecap="round"/>')

def camera(x=3, y=9):
    return (f'<rect x="{x}" y="{y}" width="10" height="7" rx="1.2" fill="none" stroke="{INK}" stroke-width="1.4"/>'
            f'<path d="M{x + 10} {y + 2} L{x + 14} {y} V{y + 7} L{x + 10} {y + 5}" fill="none" stroke="{INK}" stroke-width="1.3" stroke-linejoin="round"/>')

def half_turn(back):
    if back:
        return f'<path d="M20 9 A6 5 0 0 0 8 9" stroke="{BLUE}" stroke-width="1.6" fill="none"/><path d="M5.4 8 L10.6 8 L8 11.4 Z" fill="{BLUE}"/>'
    return f'<path d="M4 9 A6 5 0 0 1 16 9" stroke="{BLUE}" stroke-width="1.6" fill="none"/><path d="M13.4 8 L18.6 8 L16 11.4 Z" fill="{BLUE}"/>'

def cube():
    return (f'<path d="M5 9 L11 6 L17 9 L17 16 L11 19 L5 16 Z M5 9 L11 12 L17 9 M11 12 V19" stroke="{INK}" stroke-width="1.3" '
            'stroke-linejoin="round" fill="none"/>')

FACES = {'top': 'M5 9 L11 6 L17 9 L11 12 Z', 'front': 'M5 9 L11 12 L11 19 L5 16 Z', 'right': 'M11 12 L17 9 L17 16 L11 19 Z',
         'bottom': 'M5 16 L11 13 L17 16 L11 19 Z', 'back': 'M11 6 L17 9 L17 16 L11 13 Z', 'left': 'M5 9 L11 6 L11 13 L5 16 Z'}

def cube_face(face, axes=False):
    # The small cube with one face blue (a face out of sight dashed); `axes`: red and green axes on it (CPlane side).
    hidden = face in ('bottom', 'back', 'left')
    body = (f'<path d="{FACES[face]}" fill="{BLUE}" fill-opacity="{0.35 if hidden else 0.8}" stroke="{BLUE}" '
            f'stroke-width="{1 if hidden else 0}" {"stroke-dasharray=\"1.6 1.2\"" if hidden else ""}/>')
    if hidden:
        body += ('<path d="M11 13 L5 16 M11 13 L17 16 M11 13 V6" stroke="#2B2F36" stroke-width="0.9" stroke-dasharray="1.4 1.1"/>')
    body += cube()
    if axes:
        body += '<path d="M2 22 H8" stroke="#D64045" stroke-width="1.6"/><path d="M2 22 V16" stroke="#1E9650" stroke-width="1.6"/>'
    return body

def perspective_cube():
    # The cube with its three seen faces lightly blue: a view from a corner.
    return (f'<path d="M5 9 L11 6 L17 9 L17 16 L11 19 L5 16 Z" fill="{BLUE}" fill-opacity="0.25"/>' + cube())

def eye(x, y):
    return (f'<path d="M{x - 4.5} {y} Q{x} {y - 4} {x + 4.5} {y} Q{x} {y + 4} {x - 4.5} {y} Z" fill="#FFFFFF" stroke="{INK}" stroke-width="1.2"/>'
            f'<circle cx="{x}" cy="{y}" r="1.4" fill="{INK}"/>')

def arrow(x0, y0, x1, y1, color=BLUE):
    import math
    a = math.atan2(y1 - y0, x1 - x0)
    hx, hy = x1 - 3 * math.cos(a), y1 - 3 * math.sin(a)
    px, py = -math.sin(a) * 2.2, math.cos(a) * 2.2
    return (f'<path d="M{x0} {y0} L{hx:.1f} {hy:.1f}" stroke="{color}" stroke-width="1.6"/>'
            f'<path d="M{x1} {y1} L{hx + px:.1f} {hy + py:.1f} L{hx - px:.1f} {hy - py:.1f} Z" fill="{color}"/>')

def svg(comment, body):
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n  <!-- {comment} -->\n  {body}\n</svg>\n'

window = lens(9, 9, 5.5) + f'<rect x="13" y="13" width="9" height="8" fill="none" stroke="{BLUE}" stroke-width="1.3" stroke-dasharray="2 1.5"/>'
dynamic = lens(9, 11, 5.5) + arrow(20, 11, 20, 2) + arrow(20, 13, 20, 22)
target = lens(9, 9, 5.5) + f'<path d="M9 5 V13 M5 9 H13" stroke="{BLUE}" stroke-width="1.4"/><circle cx="9" cy="9" r="1.4" fill="{BLUE}"/>'
factor = lens(10, 10, 6.5) + f'<path d="M7.3 7.3 L12.7 12.7 M12.7 7.3 L7.3 12.7" stroke="{BLUE}" stroke-width="1.6" stroke-linecap="round"/>'
setview = cube() + eye(18, 5)
plan = (f'<rect x="4" y="4" width="16" height="16" fill="#1F6FEB" fill-opacity="0.15" stroke="{BLUE}" stroke-width="1.2"/>'
        f'<path d="M4 9.3 H20 M4 14.6 H20 M9.3 4 V20 M14.6 4 V20" stroke="{BLUE}" stroke-width="0.6" stroke-opacity="0.7"/>'
        f'<path d="M4 20 H17" stroke="#D64045" stroke-width="1.6"/><path d="M4 20 V7" stroke="#1E9650" stroke-width="1.6"/>')
four = (f'<rect x="3" y="3" width="18" height="18" rx="1.5" fill="none" stroke="{INK}" stroke-width="1.5"/>'
        f'<path d="M12 3 V21 M3 12 H21" stroke="{INK}" stroke-width="1.5"/>')
four_zoom = four + f'<rect x="14" y="14" width="5" height="5" fill="{BLUE}"/><rect x="5" y="5" width="5" height="5" fill="{BLUE}"/>'
maxvp = (f'<rect x="7" y="7" width="10" height="10" fill="none" stroke="{INK}" stroke-width="1.4"/>'
         + arrow(7, 7, 2.5, 2.5) + arrow(17, 7, 21.5, 2.5) + arrow(7, 17, 2.5, 21.5) + arrow(17, 17, 21.5, 21.5))
rotate = cube() + f'<path d="M3 14 A10 4.5 0 0 0 21 14" stroke="{BLUE}" stroke-width="1.6" fill="none"/><path d="M18.4 12 L22.6 13.2 L19.6 16.4 Z" fill="{BLUE}"/>'
pan = (arrow(12, 12, 12, 2) + arrow(12, 12, 12, 22) + arrow(12, 12, 2, 12) + arrow(12, 12, 22, 12)
       + f'<circle cx="12" cy="12" r="2.4" fill="{INK}"/>')

ICONS = {
    'view.undo_view': ('UndoView: a small camera and a half-round arrow ending on the left (back)', camera(5, 12) + half_turn(True)),
    'view.redo_view': ('RedoView: a small camera and a half-round arrow ending on the right (forward)', camera(5, 12) + half_turn(False)),
    'view.zoom': ('Zoom: a magnifier and a dashed window', window),
    'view.zoom.zoom_window': ('Zoom Window: a magnifier and a dashed window', window),
    'view.zoom_dynamic': ('ZoomDynamic: a magnifier with arrows up and down', dynamic),
    'view.zoom.zoom_dynamic': ('Zoom Dynamic: a magnifier with arrows up and down', dynamic),
    'view.zoom_target': ('ZoomTarget: a magnifier and blue cross hairs', target),
    'view.zoom.zoom_target': ('Zoom Target: a magnifier and blue cross hairs', target),
    'view.zoom.target': ('Zoom, Target: a magnifier and blue cross hairs', target),
    'view.zoombyscalefactor': ('Zoombyscalefactor: a magnifier with a blue times sign in it', factor),
    'view.zoom.zoom_factor': ('Zoom Factor: a magnifier with a blue times sign in it', factor),
    'view.zoom.factor': ('Zoom, Factor: a magnifier with a blue times sign in it', factor),
    'view.set_view': ('SetView: a small ink cube and an eye', setview),
    'view.plan': ('Plan: the gridded plane square on, facing you', plan),
    'view.4_view': ('4View: a square cut in four', four),
    'view.4_viewthen_zoom_all_extents': ('4View then Zoom All Extents: a square cut in four, two quarters filled', four_zoom),
    'view.4_view_zoom': ('4ViewZoom: a square cut in four, two quarters filled', four_zoom),
    'view.4_view_zoom.extents_all': ('4ViewZoom, Extents All: a square cut in four, two quarters filled', four_zoom),
    'view.max_viewport': ('MaxViewport: a box with arrows out of its four corners', maxvp),
    'view.rotate_view': ('RotateView: a small cube with a curved arrow round it', rotate),
    'view.rotate_camera': ('RotateCamera: a small camera with a blue curved arrow round under it', camera(4, 5) + f'<path d="M3 15 A10 4.5 0 0 0 21 15" stroke="{BLUE}" stroke-width="1.6" fill="none"/><path d="M18.4 13 L22.6 14.2 L19.6 17.4 Z" fill="{BLUE}"/>'),
    'view.pan': ('Pan: arrows four ways from a dot', pan),
}
for name, (x0, y0, x1, y1) in {'left': (16, 6, 6, 6), 'right': (8, 6, 18, 6), 'up': (19, 10, 19, 2), 'down': (19, 2, 19, 10)}.items():
    ICONS[f'view.rotate_camera.{name}'] = (f'RotateCamera, {name.capitalize()}: a small camera and a blue arrow {name}', camera(3, 12) + arrow(x0, y0, x1, y1))
for face in ('top', 'bottom', 'front', 'back', 'right', 'left', 'perspective'):
    for prefix in ('', 'world_', 'cplane_'):
        if prefix == 'cplane_' and face == 'perspective':
            continue
        label = ('CPlane ' if prefix == 'cplane_' else 'World ' if prefix else '') + face.capitalize()
        if face == 'perspective':
            body, what = perspective_cube() + eye(19, 5), 'a small cube seen from a corner, its faces lightly blue, and an eye'
        else:
            body = cube_face(face, axes=prefix == 'cplane_') + eye(19, 5)
            what = f'a small cube, its {face} face blue' + (', red and green axes beside it (the CPlane\'s side)' if prefix == 'cplane_' else '') + ', and an eye'
        ICONS[f'view.set_view.{prefix}{face}'] = (f'SetView, {label}: {what}', body)

# NamedCPlane (docs/commands/cplane.md): the plane with a down arrow into a tray (Save) or an arrow back out of it
# (Restore), or a list (Select).
def small_plane():
    return ('<polygon points="2,11 8,7 18,7 12,11" fill="#1F6FEB" fill-opacity="0.18" stroke="#1F6FEB" stroke-width="1.1"/>'
            '<path d="M2 11 L11.5 11" stroke="#D64045" stroke-width="1.4"/><path d="M2 11 L7.6 7.3" stroke="#1E9650" stroke-width="1.4"/>')
tray = f'<path d="M4 16 V21 H20 V16" stroke="{INK}" stroke-width="1.5" fill="none" stroke-linejoin="round"/>'
ICONS['view.named_cplane.save'] = ('NamedCPlane, Save: a small plane, an arrow down into a tray', small_plane() + tray + arrow(12, 11, 12, 19, INK))
ICONS['view.named_cplane.restore'] = ('NamedCPlane, Restore: a small plane, an arrow up out of a tray', small_plane() + tray + arrow(12, 19, 12, 12, BLUE))
ICONS['view.named_cplane.select'] = ('NamedCPlane, Select: a small plane over three lines of a list',
                                     small_plane() + f'<path d="M4 14.5 H20 M4 18 H20 M4 21.5 H14" stroke="{INK}" stroke-width="1.4" stroke-linecap="round"/>')

for icon_id, (comment, body) in ICONS.items():
    with open(os.path.join(OUT, icon_id + '.svg'), 'w') as f:
        f.write(COPYRIGHT_HEADER + svg(comment, body))
print(len(ICONS), 'icons written')
