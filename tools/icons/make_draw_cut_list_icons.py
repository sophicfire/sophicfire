#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Sophicfire's own icons for the DrawCut panel's Cutters list (card DCUT-LIST, docs/commands/draw_cut.md): the eye
(the cutter's red frame shown or hidden) and the switch (its cut on or off). Writes assets/icons/<id>.svg in the house
style of tools/icons/make_draw_cut_panel_icons.py: ink #17191C outlines, white and pale grey fills, the red #E8472B
accent. Drawn for 16 px rows, so the shapes are bold and few."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', '..', 'assets', 'icons')
# Card PROV: the copyright and licence lines every icon carries above its <svg> (tools/license/add_copyright.py).
COPYRIGHT_HEADER = '<!-- Copyright (c) 2026 Wendong Wang -->\n<!-- SPDX-License-Identifier: MPL-2.0 -->\n'
INK, RED, WHITE, G2, G4 = '#17191C', '#E8472B', '#FFFFFF', '#D3D6D2', '#8A8F94'

# An open eye over a small red frame (the cutter shown).
SHOWN = (f'<rect x="7" y="13.5" width="10" height="7" fill="none" stroke="{RED}" stroke-width="1.6" stroke-linejoin="round"/>'
         f'<path d="M2.5 9 Q12 0.5 21.5 9 Q12 17.5 2.5 9 Z" fill="{WHITE}" stroke="{INK}" stroke-width="1.6" stroke-linejoin="round"/>'
         f'<circle cx="12" cy="9" r="3" fill="{INK}"/>')
# A closed eye (lashes down) over the frame dashed grey (the cutter hidden, the cut still there).
HIDDEN = (f'<rect x="7" y="13.5" width="10" height="7" fill="none" stroke="{G4}" stroke-width="1.4" stroke-dasharray="2 1.6"/>'
          f'<path d="M2.5 7 Q12 14.5 21.5 7" fill="none" stroke="{G4}" stroke-width="1.6" stroke-linecap="round"/>'
          f'<path d="M6 10.2 L4.6 12 M12 11.6 V13.4 M18 10.2 L19.4 12" fill="none" stroke="{G4}" stroke-width="1.4" stroke-linecap="round"/>')
# A switch slid to the right, red: the cut on (a notch in its track).
CUT_ON = (f'<rect x="2.5" y="7" width="19" height="10" rx="5" fill="{RED}" stroke="{INK}" stroke-width="1.3"/>'
          f'<circle cx="16.5" cy="12" r="3.6" fill="{WHITE}" stroke="{INK}" stroke-width="1.2"/>')
# The switch slid to the left, grey, struck through: the cut off.
CUT_OFF = (f'<rect x="2.5" y="7" width="19" height="10" rx="5" fill="{G2}" stroke="{G4}" stroke-width="1.3"/>'
           f'<circle cx="7.5" cy="12" r="3.6" fill="{WHITE}" stroke="{G4}" stroke-width="1.2"/>'
           f'<path d="M3 20.5 L21 3.5" fill="none" stroke="{G4}" stroke-width="1.6" stroke-linecap="round"/>')

ICONS = {
    'drawcut.list_shown': ('Frame shown: an open eye over the cutter\'s red frame', SHOWN),
    'drawcut.list_hidden': ('Frame hidden: a closed eye over the frame dashed grey (the cut stays)', HIDDEN),
    'drawcut.list_cut_on': ('Cut on: a red switch slid on', CUT_ON),
    'drawcut.list_cut_off': ('Cut off: a grey switch slid off, struck through', CUT_OFF),
}


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, (about, body) in ICONS.items():
        svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">\n'
               f'  <!-- {name} (card DCUT-LIST): {about} (Sophicfire\'s own, docs/commands/draw_cut.md) -->\n'
               f'  {body}\n</svg>\n')
        with open(os.path.join(OUT, name + '.svg'), 'w', encoding='utf-8') as fh:
            fh.write(COPYRIGHT_HEADER + svg)
    print(f'{len(ICONS)} icons written to {os.path.normpath(OUT)}')


if __name__ == '__main__':
    main()
