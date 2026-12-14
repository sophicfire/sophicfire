#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Sophicfire's own icons for card MTOOLS (docs/commands/model_tools.md): DrawCut's plane cut and panel gap (mode, shape,
tilt, flip, lips, two common cuts) and MeshBevel. Drawn from the DrawCut panel icons' helpers (same house style: ink
outlines, white and pale grey fills, red for what the button does). Writes assets/icons/<id>.svg."""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_draw_cut_panel_icons import (INK, RED, WHITE, G1, G2, G4, PALE_RED, OUT, COPYRIGHT_HEADER, f, poly, line, dashed, circle, iso,  # noqa: E402
                                       face)

ICONS = {}


def icon(name, about, body):
    ICONS[name] = (about, body)


# A block whose right part is cut off by a slanted plane: the top and the two sides, the cut face red.
def slanted_block():
    left = poly([(3, 11), (11, 15), (11, 21), (3, 17)], G1)
    top = poly([(3, 11), (9, 8), (15.5, 11.25), (11, 15)], WHITE)
    cut = poly([(15.5, 11.25), (11, 15), (11, 21), (17, 18)], PALE_RED, RED, 1.3)
    return left + top + cut


icon('drawcut.mode_gap', 'Gap: a block split into two panels with a red gap between them (mecha panel seams)',
     iso(8.5, 11, 5.5, 7) + iso(16.5, 8, 4.5, 7) + line('M12.5 6.5 L14.5 12.5', RED, 1.6))
icon('drawcut.shape_plane', 'Plane: a block cut by a slanted red plane through a line drawn on its top',
     slanted_block() + dashed('M15.5 11.25 L20 9 L21 15 L17 18', G4) + line('M9 8 L15.5 11.25', RED, 1.4))
icon('drawcut.tilt', 'Tilt: the cutting plane leaned about its line (a red plane at an angle, its arc)',
     line('M4 20 H20', INK, 1.3) + line('M12 20 L18 6', RED, 1.8) + dashed('M12 20 V5', G4) +
     line('M12 12 A8 8 0 0 1 15.1 12.6', INK, 1.1) + circle(12, 20, 1.3, RED, None))
icon('drawcut.flip', 'Flip: the other side of the cut taken away (two red arrows across a line)',
     line('M12 3 V21', INK, 1.4) + line('M5 9 H10', RED, 1.6) + poly([(10.5, 9), (8, 7.4), (8, 10.6)], RED, None) +
     line('M19 15 H14', RED, 1.6) + poly([(13.5, 15), (16, 13.4), (16, 16.6)], RED, None))
icon('drawcut.lip_sharp', 'Lip Sharp: a SubD panel\'s cut lip creased (a sharp red corner)',
     poly([(3, 20), (3, 8), (15, 8), (15, 20)], G1, INK, 1.1) + line('M3 8 H15 V20', RED, 1.8) + dashed('M18 8 V20', G4))
icon('drawcut.lip_soft', 'Lip Soft: a SubD panel\'s cut lip kept round (a soft red corner)',
     poly([(3, 20), (3, 8), (11, 8), (15, 12), (15, 20)], G1, INK, 1.1).replace('L11 8 L15 12', 'L11 8 A4 4 0 0 1 15 12') +
     line('M3 8 H11 A4 4 0 0 1 15 12 V20', RED, 1.8) + dashed('M18 8 V20', G4))
icon('drawcut.preset_plane_cut', 'Slanted cut: a block\'s corner cut off by a tilted plane (red cut face)',
     slanted_block() + line('M9 8 L15.5 11.25', RED, 1.4))
icon('drawcut.preset_panel_gap', 'Panel gaps: a shell split into three panels by red gaps, like a mecha\'s armour',
     line('M3 18 Q3 6 12 5 Q21 6 21 18 Z', INK, 1.1).replace('fill="none"', f'fill="{G1}"') +
     line('M9 5.6 Q8 12 9.5 18 M15 5.6 Q16.5 12 14.5 18', RED, 1.7))
icon('mesh.mesh_bevel', 'Mesh Bevel: a mesh block\'s corner edge rounded in segments (red facets)',
     poly([(3, 21), (3, 10), (6, 10), (21, 10), (21, 21)], G1, INK, 1.1) +
     poly([(3, 10), (4, 6.5), (7, 4), (21, 4), (21, 10)], WHITE, INK, 1.0) +
     line('M3 10 L4 6.5 L7 4 M4 6.5 H21 M3 10 H21', RED, 1.4))

# DrawCut follow-up 2: what Mirror's X, Y, Z are taken in (MirrorFrame=).
TILTED = ('<ellipse cx="12" cy="13" rx="8" ry="4.6" transform="rotate(-30 12 13)" fill="' + G1 + '" stroke="' + INK +
          '" stroke-width="1.1"/>')
icon('drawcut.frame_object', 'Mirror in the object\'s frame: a leaning ellipsoid with its own axes in red (turned with it)',
     TILTED + line('M5.1 17 L18.9 9', RED, 1.6) + line('M9.7 9 L14.3 17', RED, 1.6) + circle(12, 13, 1.1, RED, None))
icon('drawcut.frame_world', 'Mirror in the world\'s frame: a leaning ellipsoid with the world\'s level and upright axes in red',
     TILTED + line('M3 13 H21', RED, 1.6) + line('M12 4 V22', RED, 1.6) + circle(12, 13, 1.1, RED, None))
icon('drawcut.frame_cplane', 'Mirror in the construction plane\'s frame: a grid plane with its axes in red through the object\'s middle',
     poly([(2, 16), (9, 20), (22, 15), (15, 11)], WHITE, INK, 1.0) + dashed('M5.5 18 L18.5 13 M12 13.5 L15.5 17.5', G4) +
     TILTED.replace('cy="13"', 'cy="10"').replace('rotate(-30 12 13)', 'rotate(-30 12 10)').replace('fill="' + G1 + '"', 'fill="none"') +
     line('M8.5 15.5 L15.5 15.5', RED, 1.6) + line('M12 15.5 L12 6', RED, 1.6))


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, (about, body) in ICONS.items():
        svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n'
               f'  <!-- {name} (card MTOOLS): {about} (Sophicfire\'s own, docs/commands/model_tools.md) -->\n'
               f'  {body}\n</svg>\n')
        with open(os.path.join(OUT, name + '.svg'), 'w', encoding='utf-8') as fh:
            fh.write(COPYRIGHT_HEADER + svg)
    print(f'{len(ICONS)} icons written to {os.path.normpath(OUT)}')


if __name__ == '__main__':
    main()
