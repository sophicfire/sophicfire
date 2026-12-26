// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card UVMAT, batch 2: keeps the C++ drawing of the built-in materials' patterns (src/core/MaterialPatterns.cpp) in step
// with the render window's own (data/render_window/materials.js). Runs the page's drawing here in node, with a canvas
// that only knows what those drawings use, and compares each image with the one the C++ wrote:
//     UVMAT_DUMP=/some/folder build/dnurbs_tests uvmat_7_patterns
//     node tools/eval/pattern_compare.mjs /some/folder
// Images made pixel by pixel (noise, grain, veins, stripes ...) must be the same to the byte; images drawn with shapes
// (bricks, tiles, speckles, dots) the same but for rounding. A browser's own canvas softens edges a little differently
// from both; the shapes, their places, sizes and greys are what is compared here. Exit code 1 when a material is missing on either side, a size differs, or an image is too far off.
import fs from 'node:fs';
import path from 'node:path';
import url from 'node:url';
import os from 'node:os';

const dump = process.argv[2];
if (!dump) { console.error('usage: node pattern_compare.mjs <folder written with UVMAT_DUMP>'); process.exit(2); }
const here = path.dirname(url.fileURLToPath(import.meta.url));
const source = fs.readFileSync(path.join(here, '..', '..', 'data', 'render_window', 'materials.js'), 'utf8');

// ---- a canvas that knows rectangles, ellipses, polygons and pixels set whole. Edges are softened as the C++ does it
// (a rectangle by the area of each pixel it covers, a shape by 4 x 4 points a pixel), so the two can be compared closely.
function colourOf(style) {
    const m = /^rgb\((\d+),\s*(\d+),\s*(\d+)\)$/.exec(style);
    if (m) return [+m[1], +m[2], +m[3]];
    const v = parseInt(style.replace('#', ''), 16);
    return [(v >> 16) & 255, (v >> 8) & 255, v & 255];
}
class Context {
    constructor(canvas) { this.c = canvas; this.W = canvas.width; this.H = canvas.height; this.px = new Float32Array(this.W * this.H * 4); this.fillStyle = '#000000'; this.shapes = []; this.pts = []; this.exact = false; }
    createImageData(w, h) { return { width: w, height: h, data: new Uint8ClampedArray(w * h * 4) }; }
    putImageData(img) { this.px.set(img.data); this.exact = true; }
    blend(x, y, cover, c) {
        if (x < 0 || y < 0 || x >= this.W || y >= this.H || cover <= 0) return;
        const i = (y * this.W + x) * 4, k = Math.min(1, cover);
        for (let ch = 0; ch < 3; ++ch) this.px[i + ch] = this.px[i + ch] + (c[ch] - this.px[i + ch]) * k;
    }
    fillRect(x, y, w, h) {
        if (w <= 0 || h <= 0) return;
        const c = colourOf(this.fillStyle);
        for (let j = Math.max(0, Math.floor(y)); j <= Math.min(this.H - 1, Math.ceil(y + h) - 1); ++j) {
            const cy = Math.min(j + 1, y + h) - Math.max(j, y);
            for (let i = Math.max(0, Math.floor(x)); i <= Math.min(this.W - 1, Math.ceil(x + w) - 1); ++i) this.blend(i, j, cy * (Math.min(i + 1, x + w) - Math.max(i, x)), c);
        }
    }
    shape(x0, y0, x1, y1, inside, c) {
        for (let j = Math.max(0, Math.floor(y0)); j <= Math.min(this.H - 1, Math.ceil(y1)); ++j)
            for (let i = Math.max(0, Math.floor(x0)); i <= Math.min(this.W - 1, Math.ceil(x1)); ++i) {
                let hit = 0;
                for (let sy = 0; sy < 4; ++sy) for (let sx = 0; sx < 4; ++sx) hit += inside(i + (sx + 0.5) / 4, j + (sy + 0.5) / 4) ? 1 : 0;
                if (hit) this.blend(i, j, hit / 16, c);
            }
    }
    beginPath() { this.shapes = []; this.pts = []; }
    ellipse(x, y, rx, ry, rot) { this.shapes.push({ x, y, rx, ry, rot }); }
    arc(x, y, r) { this.shapes.push({ x, y, rx: r, ry: r, rot: 0 }); }
    moveTo(x, y) { this.pts.push([x, y]); }
    lineTo(x, y) { this.pts.push([x, y]); }
    closePath() {}
    fill() {
        const c = colourOf(this.fillStyle);
        for (const s of this.shapes) {
            const r = Math.max(s.rx, s.ry), cs = Math.cos(s.rot), sn = Math.sin(s.rot);
            this.shape(s.x - r, s.y - r, s.x + r, s.y + r, (x, y) => {
                const dx = x - s.x, dy = y - s.y, a = (dx * cs + dy * sn) / s.rx, b = (-dx * sn + dy * cs) / s.ry;
                return a * a + b * b <= 1;
            }, c);
        }
        const p = this.pts;
        if (p.length >= 3) {
            const xs = p.map((q) => q[0]), ys = p.map((q) => q[1]);
            this.shape(Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys), (x, y) => {
                let inside = false;
                for (let a = 0, b = p.length - 1; a < p.length; b = a++)
                    if ((p[a][1] > y) !== (p[b][1] > y) && x < ((p[b][0] - p[a][0]) * (y - p[a][1])) / (p[b][1] - p[a][1]) + p[a][0]) inside = !inside;
                return inside;
            }, c);
        }
        this.shapes = []; this.pts = [];
    }
}
globalThis.document = { createElement: () => ({ width: 0, height: 0, getContext() { return this.ctx || (this.ctx = new Context(this)); } }) };

// ---- as much of three.js as the materials touch
const three = `
class Color { constructor() {} lerp() { return this; } setRGB() { return this; } clone() { return new Color(); } copy() { return this; } getHex() { return 0; } }
class CanvasTexture { constructor(canvas) { this.canvas = canvas; this.repeat = { x: 1, y: 1, set(x, y) { this.x = x; this.y = y; } }; } }
class Material { constructor(o) { Object.assign(this, o); } }
const THREE = { Color, CanvasTexture, MeshPhysicalMaterial: Material, MeshStandardMaterial: Material, RepeatWrapping: 1, SRGBColorSpace: 's', LinearSRGBColorSpace: 'l', DoubleSide: 2, FrontSide: 0 };
`;
const tmp = path.join(os.tmpdir(), `sf_patterns_${process.pid}.mjs`);
fs.writeFileSync(tmp, source.replace("import * as THREE from 'three';", three));
const page = await import(url.pathToFileURL(tmp).href);
fs.unlinkSync(tmp);

// ---- compare
let bad = 0, exact = 0, drawn = 0;
const seen = new Set();
const rows = [];
for (const name of Object.keys(page.presets)) {
    const m = page.presets[name]();
    for (const [kind, key] of [['map', 'map'], ['roughness', 'roughnessMap'], ['alpha', 'alphaMap']]) {
        const t = m[key];
        if (!t || !t.canvas) continue;
        const file = path.join(dump, `${name.replaceAll(' ', '_')}.${kind}.raw`);
        seen.add(path.basename(file));
        if (!fs.existsSync(file)) { console.log(`MISSING in C++: ${name} ${kind}`); ++bad; continue; }
        const buf = fs.readFileSync(file), nl = buf.indexOf(10);
        const head = buf.subarray(0, nl).toString().split(' ');
        const [w, h, ch, tw, th] = head.map(Number);
        const own = head[5] === '-' ? undefined : head[5];
        if (kind === 'map' && page.ownColours[name] !== own) { console.log(`OWN COLOUR ${name}: the page's list says ${page.ownColours[name]}, the C++ ${own}`); ++bad; }
        const data = buf.subarray(nl + 1), ctx = t.canvas.getContext('2d');
        const ax = 1 / t.repeat.x, ay = 1 / t.repeat.y;
        if (w !== ctx.W || h !== ctx.H || Math.abs(ax - tw) > 1e-9 || Math.abs(ay - th) > 1e-9) {
            console.log(`SIZE ${name} ${kind}: page ${ctx.W}x${ctx.H} over ${ax}x${ay} m, C++ ${w}x${h} over ${tw}x${th} m`); ++bad; continue;
        }
        let sum = 0, worst = 0, far = 0;
        for (let i = 0; i < w * h; ++i)
            for (let k = 0; k < Math.min(ch, 3); ++k) {
                const d = Math.abs(Math.round(ctx.px[i * 4 + (ch === 1 ? 0 : k)]) - data[i * ch + k]);
                sum += d; worst = Math.max(worst, d); far += d > 2 ? 1 : 0;
            }
        const n = w * h * Math.min(ch, 3), mean = sum / n, farShare = far / n;
        // Pixel by pixel: the same bytes. Shapes: the same but for rounding (a pixel one or two off where shapes overlap).
        const ok = ctx.exact ? worst === 0 : mean < 0.05 && farShare < 0.001;
        if (ctx.exact) ++exact; else ++drawn;
        if (!ok) ++bad;
        rows.push(`${ok ? 'ok  ' : 'FAIL'} ${name.padEnd(28)} ${kind.padEnd(9)} ${ctx.exact ? 'pixels' : 'shapes'}  mean ${mean.toFixed(3)}  worst ${String(worst).padStart(3)}  far ${(farShare * 100).toFixed(2)}%`);
    }
}
for (const f of fs.readdirSync(dump)) if (f.endsWith('.raw') && !seen.has(f)) { console.log(`MISSING in the page: ${f}`); ++bad; }
console.log(rows.join('\n'));
console.log(`${exact} images made pixel by pixel (must be the same), ${drawn} drawn with shapes (the same but for rounding); ${bad} wrong`);
process.exit(bad ? 1 : 0);
