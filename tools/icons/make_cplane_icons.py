#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""DNURBS's own CPlane icons (docs/commands/cplane.md, item 7): a blue gridded plane seen at a slant with its red x
and green y axes, and a mark for each option. Writes assets/icons/<id>.svg."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', '..', 'assets', 'icons')
# Card PROV: the copyright and licence lines every icon carries above its <svg> (tools/license/add_copyright.py).
COPYRIGHT_HEADER = '<!-- Copyright (c) 2026 Wendong Wang -->\n<!-- SPDX-License-Identifier: MPL-2.0 -->\n'
INK, BLUE, RED, GREEN = '#2B2F36', '#1F6FEB', '#D64045', '#1E9650'

def plane(dx=0, dy=0, tilt=False):
    # A parallelogram (the plane at a slant) with two grid lines each way, and its axes from the near corner.
    if tilt:
        pts = [(4, 13), (13, 7), (21, 11), (12, 17)]
    else:
        pts = [(2, 15), (9, 10), (22, 10), (15, 15)]
    pts = [(x + dx, y + dy) for x, y in pts]
    a, b, c, d = pts
    def lerp(p, q, t):
        return (p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t)
    g = []
    for t in (1 / 3, 2 / 3):
        p, q = lerp(a, b, t), lerp(d, c, t)
        g.append(f'M{p[0]:.1f} {p[1]:.1f} L{q[0]:.1f} {q[1]:.1f}')
        p, q = lerp(a, d, t), lerp(b, c, t)
        g.append(f'M{p[0]:.1f} {p[1]:.1f} L{q[0]:.1f} {q[1]:.1f}')
    poly = ' '.join(f'{x:.1f},{y:.1f}' for x, y in pts)
    x_end = lerp(a, d, 0.95)
    y_end = lerp(a, b, 0.95)
    return (f'<polygon points="{poly}" fill="#1F6FEB" fill-opacity="0.16" stroke="{BLUE}" stroke-width="1.1" stroke-linejoin="round"/>'
            f'<path d="{" ".join(g)}" stroke="{BLUE}" stroke-width="0.6" stroke-opacity="0.7" fill="none"/>'
            f'<path d="M{a[0]:.1f} {a[1]:.1f} L{x_end[0]:.1f} {x_end[1]:.1f}" stroke="{RED}" stroke-width="1.5" stroke-linecap="round"/>'
            f'<path d="M{a[0]:.1f} {a[1]:.1f} L{y_end[0]:.1f} {y_end[1]:.1f}" stroke="{GREEN}" stroke-width="1.5" stroke-linecap="round"/>')

def dot(x, y, r=1.7, color=INK):
    return f'<circle cx="{x}" cy="{y}" r="{r}" fill="{color}"/>'

def arrow_up(x, y0, y1):
    return (f'<path d="M{x} {y0} V{y1 + 2.5}" stroke="{INK}" stroke-width="1.4"/>'
            f'<path d="M{x} {y1} L{x - 2.2} {y1 + 3} H{x + 2.2} Z" fill="{INK}"/>')

def curl(cx, cy, r, back=False):
    # A round arrow: most of a circle, its head at the end.
    import math
    a0, a1 = (200, -60) if not back else (-20, 240)
    p0 = (cx + r * math.cos(math.radians(a0)), cy - r * math.sin(math.radians(a0)))
    p1 = (cx + r * math.cos(math.radians(a1)), cy - r * math.sin(math.radians(a1)))
    sweep = 1 if not back else 0
    head = f'<circle cx="{p1[0]:.1f}" cy="{p1[1]:.1f}" r="1.6" fill="{INK}"/>'
    return f'<path d="M{p0[0]:.1f} {p0[1]:.1f} A{r} {r} 0 1 {sweep} {p1[0]:.1f} {p1[1]:.1f}" stroke="{INK}" stroke-width="1.4" fill="none"/>' + head

def turn(back):
    # Half a circle over the plane with its head at one end: back (undo) ends on the left, forward (redo) on the right.
    if back:
        return (f'<path d="M18 9 A6 5.5 0 0 0 6 9" stroke="{INK}" stroke-width="1.5" fill="none"/>'
                f'<path d="M3.4 8 L8.6 8 L6 11.6 Z" fill="{INK}"/>')
    return (f'<path d="M6 9 A6 5.5 0 0 1 18 9" stroke="{INK}" stroke-width="1.5" fill="none"/>'
            f'<path d="M15.4 8 L20.6 8 L18 11.6 Z" fill="{INK}"/>')

def cube(face):
    # A small ink cube with one face blue: top, bottom, front, back, right, left.
    f = {'top': 'M5 8 L12 4.5 L19 8 L12 11.5 Z', 'front': 'M5 8 L12 11.5 L12 20 L5 16.5 Z', 'right': 'M12 11.5 L19 8 L19 16.5 L12 20 Z'}
    hidden = {'bottom': 'M5 16.5 L12 13 L19 16.5 L12 20 Z', 'back': 'M12 4.5 L19 8 L19 16.5 L12 13 Z', 'left': 'M5 8 L12 4.5 L12 13 L5 16.5 Z'}
    shade = f.get(face) or hidden.get(face)
    dashed = face in hidden
    return (f'<path d="{shade}" fill="{BLUE}" fill-opacity="{0.35 if dashed else 0.75}" stroke="{BLUE}" stroke-width="{1 if dashed else 0}" '
            f'{"stroke-dasharray=\"1.6 1.2\"" if dashed else ""}/>'
            f'<path d="M5 8 L12 4.5 L19 8 L19 16.5 L12 20 L5 16.5 Z M5 8 L12 11.5 L19 8 M12 11.5 V20" stroke="{INK}" stroke-width="1.3" '
            f'stroke-linejoin="round" fill="none"/>')

def svg(comment, body):
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n  <!-- {comment} -->\n  {body}\n</svg>\n'

ICONS = {
    'view.cplane': ('CPlane: the plane and a dot at its new origin', plane() + dot(15, 6, 2, INK) + '<path d="M15 8.5 V12" stroke="#2B2F36" stroke-width="1.2" stroke-dasharray="1.4 1"/>'),
    'view.cplane.origin': ('CPlane, Origin: the plane and a dot at its new origin', plane() + dot(15, 6, 2, INK) + '<path d="M15 8.5 V12" stroke="#2B2F36" stroke-width="1.2" stroke-dasharray="1.4 1"/>'),
    'view.cplane.elevation': ('CPlane, Elevation: the plane and an arrow straight up from it', plane(dy=3) + arrow_up(17, 12, 2)),
    'view.cplane.rotate': ('CPlane, Rotate: the plane and a round arrow over it', plane(dy=3) + curl(12, 7, 4.5)),
    'view.cplane.3_point': ('CPlane, 3Point: a tilted plane through three ink dots', plane(tilt=True) + dot(4, 13) + dot(13, 7) + dot(12, 17)),
    'view.cplane.3_points': ('CPlane, 3 Points: a tilted plane through three ink dots', plane(tilt=True) + dot(4, 13) + dot(13, 7) + dot(12, 17)),
    'view.cplane.xaxis': ('CPlane, XAxis: the plane, its red x axis thick with a dot at its end', plane() + '<path d="M2 15 L14.6 14.8" stroke="#D64045" stroke-width="2.6" stroke-linecap="round"/>' + dot(15.5, 14.8, 1.6, RED)),
    'view.cplane.x_axis': ('CPlane, X Axis: the plane, its red x axis thick with a dot at its end', plane() + '<path d="M2 15 L14.6 14.8" stroke="#D64045" stroke-width="2.6" stroke-linecap="round"/>' + dot(15.5, 14.8, 1.6, RED)),
    'view.cplane.zaxis': ('CPlane, ZAxis: the plane and a thick blue z axis standing up from its corner', plane(dx=2) + '<path d="M4 15 V4" stroke="#1F6FEB" stroke-width="2.4" stroke-linecap="round"/>' + dot(4, 3.5, 1.6, BLUE)),
    'view.cplane.z_axis': ('CPlane, Z Axis: the plane and a thick blue z axis standing up from its corner', plane(dx=2) + '<path d="M4 15 V4" stroke="#1F6FEB" stroke-width="2.4" stroke-linecap="round"/>' + dot(4, 3.5, 1.6, BLUE)),
    'view.cplane.object': ('CPlane, Object: the plane lying on a small ink box', '<rect x="7" y="13" width="10" height="8" fill="none" stroke="#2B2F36" stroke-width="1.3"/>' + plane(dy=-3)),
    'view.cplane.to_object': ('CPlane, To Object: the plane lying on a small ink box', '<rect x="7" y="13" width="10" height="8" fill="none" stroke="#2B2F36" stroke-width="1.3"/>' + plane(dy=-3)),
    'view.cplane.surface': ('CPlane, Surface: an ink curved surface and the plane touching it', '<path d="M2 20 Q12 10 22 20" stroke="#2B2F36" stroke-width="1.4" fill="none"/>' + plane(dy=-1.5)),
    'view.cplane.curve': ('CPlane, Curve: an ink curve passing through a plane standing across it', '<path d="M2 18 Q8 4 22 8" stroke="#2B2F36" stroke-width="1.5" fill="none"/>' + '<polygon points="7,4 12,6 12,18 7,16" fill="#1F6FEB" fill-opacity="0.2" stroke="#1F6FEB" stroke-width="1.1"/>' + '<path d="M7 16 L11.6 17.8" stroke="#D64045" stroke-width="1.5"/><path d="M7 16 V5" stroke="#1E9650" stroke-width="1.5"/>'),
    'view.cplane.perpendicular_to_curve': ('CPlane, Perpendicular to Curve: an ink curve through a plane standing across it', '<path d="M2 18 Q8 4 22 8" stroke="#2B2F36" stroke-width="1.5" fill="none"/>' + '<polygon points="7,4 12,6 12,18 7,16" fill="#1F6FEB" fill-opacity="0.2" stroke="#1F6FEB" stroke-width="1.1"/>' + '<path d="M7 16 L11.6 17.8" stroke="#D64045" stroke-width="1.5"/><path d="M7 16 V5" stroke="#1E9650" stroke-width="1.5"/>'),
    'view.cplane.vertical': ('CPlane, Vertical: the plane standing up', '<polygon points="5,20 5,6 17,3 17,17" fill="#1F6FEB" fill-opacity="0.16" stroke="#1F6FEB" stroke-width="1.1"/><path d="M5 20 L16.4 17.1" stroke="#D64045" stroke-width="1.5" stroke-linecap="round"/><path d="M5 20 V6.6" stroke="#1E9650" stroke-width="1.5" stroke-linecap="round"/>'),
    'view.cplane.view': ('CPlane, View: the plane square on, facing you, and an eye', '<rect x="3" y="7" width="13" height="13" fill="#1F6FEB" fill-opacity="0.16" stroke="#1F6FEB" stroke-width="1.1"/><path d="M3 20 H15" stroke="#D64045" stroke-width="1.5"/><path d="M3 20 V8" stroke="#1E9650" stroke-width="1.5"/><path d="M14 5 Q18 1.5 22 5 Q18 8.5 14 5 Z" fill="none" stroke="#2B2F36" stroke-width="1.2"/><circle cx="18" cy="5" r="1.2" fill="#2B2F36"/>'),
    'view.cplane.to_view': ('CPlane, ToView: the plane square on, facing you, and an eye', '<rect x="3" y="7" width="13" height="13" fill="#1F6FEB" fill-opacity="0.16" stroke="#1F6FEB" stroke-width="1.1"/><path d="M3 20 H15" stroke="#D64045" stroke-width="1.5"/><path d="M3 20 V8" stroke="#1E9650" stroke-width="1.5"/><path d="M14 5 Q18 1.5 22 5 Q18 8.5 14 5 Z" fill="none" stroke="#2B2F36" stroke-width="1.2"/><circle cx="18" cy="5" r="1.2" fill="#2B2F36"/>'),
    'view.undo_cplane_change': ('UndoCPlaneChange: the plane and a half-round arrow ending on the left (back)', plane(dy=4) + turn(True)),
    'view.redo_cplane_change': ('RedoCPlaneChange: the plane and a half-round arrow ending on the right (forward)', plane(dy=4) + turn(False)),
    'cplane.undo_cplane': ('UndoCPlane: the plane and a half-round arrow ending on the left (back)', plane(dy=4) + turn(True)),
    'cplane.redo_cplane': ('RedoCPlane: the plane and a half-round arrow ending on the right (forward)', plane(dy=4) + turn(False)),
}
for face in ('top', 'bottom', 'front', 'back', 'right', 'left'):
    name = face.capitalize()
    ICONS[f'view.cplane_{face}'] = (f'CPlane{name}: a small ink cube, its {face} face blue', cube(face))
    ICONS[f'view.cplane.world_{face}'] = (f'CPlane, World {name}: a small ink cube, its {face} face blue', cube(face))

for icon_id, (comment, body) in ICONS.items():
    with open(os.path.join(OUT, icon_id + '.svg'), 'w') as f:
        f.write(COPYRIGHT_HEADER + svg(comment, body))
print(len(ICONS), 'icons written')
