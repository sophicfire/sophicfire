#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""DNURBS's own app icon: flat and plain, so it reads at Dock size. A white circle in its square control
polygon, with the four corner control points, on a near-black rounded square. Writes assets/app/DNURBS.svg,
then DNURBS.icns via render_svg.swift and iconutil (macOS)."""
import os, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'assets', 'app')

CENTER, RADIUS = 512, 220


def icon():
    lo, hi = CENTER - RADIUS, CENTER + RADIUS
    # Card PROV: who made it, above the element (the copyright and licence lines every icon has) and inside it.
    s = ('<!-- Copyright (c) 2026 Wendong Wang -->\n<!-- SPDX-License-Identifier: MPL-2.0 -->\n'
         '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024">'
         '<metadata>Sophicfire app icon. Copyright (c) 2026 Wendong Wang. "Sophicfire" and this logo are trademarks of '
         'Wendong Wang; the MPL-2.0 grants no rights in them.</metadata><defs>'
         '<filter id="sh" x="-10%" y="-10%" width="120%" height="130%"><feDropShadow dx="0" dy="10" stdDeviation="12" flood-opacity="0.22"/></filter></defs>'
         '<rect x="100" y="100" width="824" height="824" rx="185" fill="#0B0D12" filter="url(#sh)"/>')
    s += '<rect x="%d" y="%d" width="%d" height="%d" fill="none" stroke="#5B6475" stroke-width="12"/>' % (lo, lo, 2 * RADIUS, 2 * RADIUS)
    s += '<circle cx="%d" cy="%d" r="%d" fill="none" stroke="#FFFFFF" stroke-width="56"/>' % (CENTER, CENTER, RADIUS)
    for x, y in [(lo, lo), (hi, lo), (hi, hi), (lo, hi)]:
        s += '<rect x="%d" y="%d" width="52" height="52" fill="#FFFFFF"/>' % (x - 26, y - 26)
    return s + '</svg>\n'


def main():
    os.makedirs(OUT, exist_ok=True)
    svg = os.path.join(OUT, 'DNURBS.svg')
    open(svg, 'w').write(icon())
    if sys.platform != 'darwin':
        return
    tmp = tempfile.mkdtemp()
    iconset = os.path.join(tmp, 'DNURBS.iconset')
    os.makedirs(iconset)
    # Each size drawn straight from the SVG (Quick Look's thumbnails are not transparent).
    render = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'render_svg.swift')
    names = {16: ['icon_16x16'], 32: ['icon_16x16@2x', 'icon_32x32'], 64: ['icon_32x32@2x'], 128: ['icon_128x128'],
             256: ['icon_128x128@2x', 'icon_256x256'], 512: ['icon_256x256@2x', 'icon_512x512'], 1024: ['icon_512x512@2x']}
    for size, files in names.items():
        for nm in files:
            subprocess.run(['swift', render, svg, os.path.join(iconset, nm + '.png'), str(size)], check=True)
    subprocess.run(['iconutil', '-c', 'icns', iconset, '-o', os.path.join(OUT, 'DNURBS.icns')], check=True)
    shutil.rmtree(tmp)


if __name__ == '__main__':
    main()
