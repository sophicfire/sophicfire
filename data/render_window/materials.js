// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-MAT (docs/commands/render_window.md): the render window's materials. three.js's own materials
// (MeshPhysicalMaterial: transmission, ior, thickness, clearcoat, sheen, anisotropy ...; MeshStandardMaterial) with
// good values, chosen for each object from what is known about it: Sophicfire's building pieces by their kind, words in
// the object's name or layer (Chinese and English), its own opacity and metallic values; otherwise its colour. Textures
// are drawn in a canvas here (no image files). Scene code overrides any of it with sf.material(match, material).
import * as THREE from 'three';

// ---------------------------------------------------------------- textures drawn in a canvas, the same every time
function seeded(seed) {
    let s = seed % 2147483647 || 1;
    return () => ((s = (s * 16807) % 2147483647) / 2147483647);
}
function canvasOf(size) {
    const c = document.createElement('canvas');
    c.width = c.height = size;
    return c;
}
// Smooth value noise in [0, 1], tileable over `cells`.
function noise2(rand, cells) {
    const g = Array.from({ length: cells * cells }, rand);
    const at = (i, j) => g[((j % cells + cells) % cells) * cells + ((i % cells + cells) % cells)];
    return (x, y) => {
        const i = Math.floor(x), j = Math.floor(y), fx = x - i, fy = y - j;
        const sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
        const a = at(i, j) + (at(i + 1, j) - at(i, j)) * sx;
        const b = at(i, j + 1) + (at(i + 1, j + 1) - at(i, j + 1)) * sx;
        return a + (b - a) * sy;
    };
}
function texture(canvas, metresAcross, colour) {
    const t = new THREE.CanvasTexture(canvas);
    t.wrapS = t.wrapT = THREE.RepeatWrapping;
    // UVs are in metres (surface_uv.js): one canvas covers metresAcross (or [across, up]) metres.
    const [ax, ay] = Array.isArray(metresAcross) ? metresAcross : [metresAcross, metresAcross];
    t.repeat.set(1 / ax, 1 / ay);
    t.anisotropy = 8;
    if (colour) t.colorSpace = THREE.SRGBColorSpace;
    return t;
}
const textureCache = new Map();
function cached(name, make) {
    if (!textureCache.has(name)) textureCache.set(name, make());
    return textureCache.get(name);
}
// A grey picture from f(u, v) in [0, 1] (u, v in [0, 1)), with lo..hi the darkest and lightest.
function greyCanvas(size, f, lo, hi) {
    const c = canvasOf(size), ctx = c.getContext('2d'), img = ctx.createImageData(size, size);
    for (let y = 0; y < size; ++y)
        for (let x = 0; x < size; ++x) {
            const v = Math.round((lo + (hi - lo) * Math.min(1, Math.max(0, f(x / size, y / size)))) * 255), i = (y * size + x) * 4;
            img.data[i] = img.data[i + 1] = img.data[i + 2] = v;
            img.data[i + 3] = 255;
        }
    ctx.putImageData(img, 0, 0);
    return c;
}
function fbm(n, u, v, scales) {
    let s = 0, w = 0, a = 1;
    for (const k of scales) { s += a * n(u * k, v * k); w += a; a *= 0.5; }
    return s / w;
}
export const textures = {
    // Concrete: soft blotches and fine grain; 2 m across.
    concrete: () => cached('concrete', () => {
        const n = noise2(seeded(11), 64);
        const c = greyCanvas(512, (u, v) => 0.55 * fbm(n, u, v, [4, 8, 16, 32, 64]) + 0.45 * n(u * 64 * 7.3 % 64, v * 64 * 7.3 % 64), 0.78, 1.0);
        return { map: texture(c, 2, true), roughnessMap: texture(c, 2, false) };
    }),
    // Stone: pale with speckles and faint veins; 1.5 m across.
    stone: () => cached('stone', () => {
        const n = noise2(seeded(23), 64), r = seeded(5);
        const speck = new Float32Array(512 * 512).map(() => (r() < 0.04 ? r() : 0));
        const c = greyCanvas(512, (u, v) => {
            const vein = Math.abs(Math.sin((u + 0.35 * fbm(n, u, v, [4, 8, 16])) * Math.PI * 6));
            return 0.88 - 0.12 * Math.pow(1 - vein, 8) - 0.4 * speck[Math.floor(v * 512) * 512 + Math.floor(u * 512)] + 0.08 * fbm(n, u, v, [16, 32]);
        }, 0.7, 1.0);
        return { map: texture(c, 1.5, true) };
    }),
    // Wood: rings and grain along u; 1 m across.
    wood: () => cached('wood', () => {
        const n = noise2(seeded(37), 64);
        const c = greyCanvas(512, (u, v) => {
            const w = v * 18 + 2.5 * fbm(n, u * 0.25, v, [4, 8]);
            const ring = 0.5 + 0.5 * Math.sin(w * Math.PI * 2);
            return 0.55 + 0.3 * Math.pow(ring, 3) + 0.15 * n(u * 64, v * 4);
        }, 0.55, 1.0);
        return { map: texture(c, 1, true) };
    }),
    // Brick: 215 x 65 mm bricks, 10 mm joints, every other course shifted; 0.9 m across.
    brick: () => cached('brick', () => {
        const size = 512, c = canvasOf(size), ctx = c.getContext('2d'), rand = seeded(53);
        const px = size / 0.9, bw = 0.225 * px, bh = 0.075 * px, joint = 0.01 * px;
        ctx.fillStyle = '#c9c3b8';
        ctx.fillRect(0, 0, size, size);
        for (let row = 0; row * bh < size; ++row)
            for (let col = -1; col * bw < size + bw; ++col) {
                const x = col * bw + (row % 2 ? bw / 2 : 0), y = row * bh;
                const k = 0.75 + 0.25 * rand();
                ctx.fillStyle = `rgb(${Math.round(255 * k)}, ${Math.round(255 * k * 0.97)}, ${Math.round(255 * k * 0.95)})`;
                ctx.fillRect(x + joint / 2, y + joint / 2, bw - joint, bh - joint);
            }
        return { map: texture(c, 0.9, true) };
    }),
    // Fine lines along u (brushed metal's roughness).
    brushed: () => cached('brushed', () => {
        const r = seeded(71), rows = new Float32Array(512).map(() => r());
        const c = greyCanvas(512, (u, v) => rows[Math.floor(v * 512)], 0.25, 0.55);
        return { roughnessMap: texture(c, 0.5, false) };
    }),
};

// ---------------------------------------------------------------- card THREE-MAT3: patterns at real size, for the library
// Each drawn once (cached by its name), grey unless said: the material's colour tints it.
const clamp01 = (v) => Math.min(1, Math.max(0, v));
const greyOf = (v) => { const g = Math.round(clamp01(v) * 255); return `rgb(${g}, ${g}, ${g})`; };
function hexRgb(hex) { const v = parseInt(hex.replace('#', ''), 16); return [(v >> 16) & 255, (v >> 8) & 255, v & 255]; }
export const T = {
    // Blocks with joints (bricks, tiles, pavers, setts, roof tiles, boards): w x h metres, joint metres, every other row
    // moved by offset x w; vary: how much the blocks differ; jointShade: the joints' grey; grain: wood grain in the blocks.
    grid: (key, o) => cached('grid:' + key, () => {
        const cols = o.cols || Math.max(1, Math.round(1.2 / o.w)), rows = o.rows || Math.max(2, 2 * Math.round(0.6 / o.h));
        const ax = cols * o.w, ay = rows * o.h, W = 512, H = Math.max(16, Math.min(1024, Math.round((W * ay) / ax)));
        const c = canvasOf(W); c.height = H;
        const g = c.getContext('2d'), rand = seeded(key.length * 977 + 13), px = W / ax, py = H / ay;
        g.fillStyle = greyOf(Math.min(1, (o.jointShade === undefined ? 0.8 : o.jointShade) * 0.8));
        g.fillRect(0, 0, W, H);
        const n = o.grain ? noise2(seeded(41), 64) : null;
        for (let r = 0; r < rows; ++r)
            for (let k = -1; k <= cols; ++k) {
                const x = (k + (r % 2 ? o.offset || 0 : 0)) * o.w * px, y = r * o.h * py, j = (o.joint || 0) / 2;
                const v = 1 - (o.vary || 0) * rand();
                const x0 = x + j * px, y0 = y + j * py, w = o.w * px - 2 * j * px, h = o.h * py - 2 * j * py;
                if (!n) { g.fillStyle = greyOf(v); g.fillRect(x0, y0, w, h); continue; }
                for (let yy = Math.floor(y0); yy < y0 + h; ++yy) {
                    const grain = 0.82 + 0.18 * n((yy / H) * 64 * 3 + r * 7.1, k * 3.3);
                    g.fillStyle = greyOf(v * grain);
                    g.fillRect(x0, yy, w, 1);
                }
            }
        return { map: texture(c, [ax, ay], true) };
    }),
    // Lines every `period` metres, `line` wide ('v': upright lines along the wall; 'h': level); lo the line, hi between;
    // smooth: a wave (corrugated); asRoughness: a roughness map (glass), else a colour map.
    stripes: (key, period, line, dir, lo, hi, asRoughness, smooth) => cached('stripes:' + key, () => {
        const count = Math.max(1, Math.round(0.5 / period)), across = count * period;
        const c = greyCanvas(256, (u, v) => {
            const t = ((dir === 'h' ? v : u) * count) % 1;
            if (smooth) return (lo + (hi - lo) * (0.5 + 0.5 * Math.cos(t * 2 * Math.PI)) - lo) / (hi - lo);
            return t * period < line ? 0 : 1;
        }, lo, hi);
        return asRoughness ? { roughnessMap: texture(c, across, false) } : { map: texture(c, across, true) };
    }),
    // Small stones or grains of `size` metres covering about `density` of the surface, each lo..1 grey on white.
    speckle: (key, density, lo, hi, size) => cached('speckle:' + key, () => {
        const across = Math.min(1, Math.max(0.12, size * 60)), W = 512, px = W / across;
        const c = canvasOf(W), g = c.getContext('2d'), rand = seeded(key.length * 131 + 7);
        g.fillStyle = greyOf(hi);
        g.fillRect(0, 0, W, W);
        const r = Math.max(0.8, size * px * 0.5), count = Math.round((density * W * W) / (Math.PI * r * r));
        for (let i = 0; i < count; ++i) {
            const x = rand() * W, y = rand() * W, rr = r * (0.5 + rand());
            g.fillStyle = greyOf(lo + (hi - lo) * rand());
            for (const dx of [0, -W, W]) for (const dy of [0, -W, W]) {   // across the edges: it tiles
                if (x + dx < -rr || x + dx > W + rr || y + dy < -rr || y + dy > W + rr) continue;
                g.beginPath(); g.ellipse(x + dx, y + dy, rr, rr * (0.6 + 0.4 * rand()), rand() * Math.PI, 0, 2 * Math.PI); g.fill();
            }
        }
        return { map: texture(c, across, true) };
    }),
    // Soft blotches `across` metres; asMap: a colour map, else a roughness map.
    noise: (key, across, lo, hi, asMap) => cached('noise:' + key, () => {
        const n = noise2(seeded(key.length * 53 + 3), 64);
        const c = greyCanvas(512, (u, v) => fbm(n, u, v, [4, 8, 16, 32, 64]), lo, hi);
        return asMap ? { map: texture(c, across, true) } : { roughnessMap: texture(c, across, false) };
    }),
    // Colours from a palette by blotches (rust, patina, grass, a green roof): a colour map, the material white.
    paint: (key, palette, across) => cached('paint:' + key, () => {
        const n = noise2(seeded(key.length * 71 + 5), 64), m = noise2(seeded(key.length * 19 + 2), 64), cols = palette.map(hexRgb);
        const c = canvasOf(512), g = c.getContext('2d'), img = g.createImageData(512, 512);
        for (let y = 0; y < 512; ++y)
            for (let x = 0; x < 512; ++x) {
                const u = x / 512, v = y / 512;
                const t = clamp01(fbm(n, u, v, [4, 8, 16, 32]) * 1.4 - 0.2) * (cols.length - 1);
                const i = Math.min(cols.length - 2, Math.floor(t)), f = t - i, grain = 0.85 + 0.3 * m(u * 64 * 5.7 % 64, v * 64 * 5.7 % 64);
                const k = (y * 512 + x) * 4;
                for (let ch = 0; ch < 3; ++ch) img.data[k + ch] = Math.min(255, (cols[i][ch] + (cols[i + 1][ch] - cols[i][ch]) * f) * grain);
                img.data[k + 3] = 255;
            }
        g.putImageData(img, 0, 0);
        return { map: texture(c, across, true) };
    }),
    // Round dots every `pitch` metres (rows staggered), radius r: frit dots as a roughness map, or holes as an alpha map.
    dots: (key, pitch, r, asRoughness) => cached('dots:' + key, () => {
        const count = Math.max(2, 2 * Math.round(0.1 / pitch)), across = count * pitch, W = 512, px = W / across;
        const c = canvasOf(W), g = c.getContext('2d');
        g.fillStyle = asRoughness ? greyOf(0.03) : '#ffffff';
        g.fillRect(0, 0, W, W);
        g.fillStyle = asRoughness ? '#ffffff' : '#000000';
        for (let j = 0; j <= count; ++j)
            for (let i = -1; i <= count; ++i) {
                g.beginPath(); g.arc((i + (j % 2 ? 0.5 : 0) + 0.5) * pitch * px, (j + 0.5) * pitch * px, r * px, 0, 2 * Math.PI); g.fill();
            }
        return asRoughness ? { roughnessMap: texture(c, across, false), map: null } : { alphaMap: texture(c, across, false), transparent: false };
    }),
    // Diamond openings pitch x h metres (expanded metal): an alpha map.
    diamond: (key, pitch, h) => cached('diamond:' + key, () => {
        const cols = Math.max(2, Math.round(0.3 / pitch)), rows = 2 * Math.max(1, Math.round(0.15 / h)), ax = cols * pitch, ay = rows * h;
        const W = 512, H = Math.round((W * ay) / ax), c = canvasOf(W);
        c.height = H;
        const g = c.getContext('2d'), sx = W / ax, sy = H / ay;
        g.fillStyle = '#ffffff'; g.fillRect(0, 0, W, H);
        g.fillStyle = '#000000';
        for (let j = 0; j <= rows; ++j)
            for (let i = -1; i <= cols; ++i) {
                const cx = (i + (j % 2 ? 0.5 : 0)) * pitch * sx, cy = j * h * sy, hw = pitch * sx * 0.36, hh = h * sy * 0.36;
                g.beginPath(); g.moveTo(cx - hw, cy); g.lineTo(cx, cy - hh); g.lineTo(cx + hw, cy); g.lineTo(cx, cy + hh); g.closePath(); g.fill();
            }
        return { alphaMap: texture(c, [ax, ay], false), transparent: false };
    }),
    // Boards `width` x `length` metres with gaps (decking, board-formed concrete, CLT lamellae, bamboo strips).
    boards: (key, width, length, gap, jointShade, grain) =>
        T.grid(key, { w: length, h: width, joint: gap, offset: 0.37, vary: 0.18, jointShade, grain, cols: 1, rows: Math.max(2, 2 * Math.round(0.6 / width)) }),
    // Marble with strong grey veins.
    veins: (key, across, strength) => cached('veins:' + key, () => {
        const n = noise2(seeded(29), 64);
        const c = greyCanvas(512, (u, v) => {
            const vein = Math.abs(Math.sin((u * 1.5 + v * 0.6 + 0.6 * fbm(n, u, v, [2, 4, 8, 16])) * Math.PI * 4));
            return 1 - strength * Math.pow(1 - vein, 14) - 0.05 * fbm(n, u, v, [16, 32]);
        }, 0.4, 1.0);
        return { map: texture(c, across, true) };
    }),
    // Travertine: level bands and small elongated pores.
    travertine: (key, across) => cached('travertine:' + key, () => {
        const n = noise2(seeded(61), 64), p = noise2(seeded(62), 64);
        const c = greyCanvas(512, (u, v) => {
            const band = 0.9 + 0.08 * Math.sin((v * 22 + 1.5 * fbm(n, u, v, [2, 4])) * Math.PI);
            const pore = p(u * 64 * 2 % 64, v * 64 * 9 % 64) > 0.8 ? 0.55 : 1;
            return band * pore;
        }, 0.55, 1.0);
        return { map: texture(c, across, true) };
    }),
    // Slate: thin dark layers.
    slate: (key, across) => cached('slate:' + key, () => {
        const n = noise2(seeded(67), 64);
        const c = greyCanvas(512, (u, v) => 0.75 + 0.25 * n(u * 3 * 4, v * 64 * 0.9 % 64) * fbm(n, u, v, [4, 8]), 0.6, 1.0);
        return { map: texture(c, across, true) };
    }),
    // Terrazzo: chips of stone in a pale ground (a colour map).
    terrazzo: (key, across) => cached('terrazzo:' + key, () => {
        const c = canvasOf(512), g = c.getContext('2d'), rand = seeded(83);
        g.fillStyle = '#e7e3db'; g.fillRect(0, 0, 512, 512);
        const chips = ['#9a958d', '#5d5a56', '#c9b79a', '#f4f2ee', '#b08f78', '#7b8a8c'];
        for (let i = 0; i < 1400; ++i) {
            const x = rand() * 512, y = rand() * 512, r = 1.5 + rand() * rand() * 9;
            g.fillStyle = chips[Math.floor(rand() * chips.length)];
            g.beginPath();
            const k = 5 + Math.floor(rand() * 3);
            for (let j = 0; j < k; ++j) {
                const a = (j / k) * 2 * Math.PI, rr = r * (0.6 + 0.5 * rand());
                g.lineTo(x + Math.cos(a) * rr, y + Math.sin(a) * rr);
            }
            g.fill();
        }
        return { map: texture(c, across, true) };
    }),
};

// ---------------------------------------------------------------- the materials
const physical = (o) => Object.assign(new THREE.MeshPhysicalMaterial(o), { side: THREE.DoubleSide, shadowSide: THREE.FrontSide });
const standard = (o) => Object.assign(new THREE.MeshStandardMaterial(o), { side: THREE.DoubleSide, shadowSide: THREE.FrontSide });
const srgb = (hex) => new THREE.Color(hex);
const linear = (rgb) => new THREE.Color().setRGB(rgb[0], rgb[1], rgb[2], THREE.LinearSRGBColorSpace);

// Glass: clear, the colour only a tint. `rgb` linear; `strength` how much of it.
function glass(rgb, strength = 0.12, extra = {}) {
    const tint = new THREE.Color(1, 1, 1).lerp(rgb ? linear(rgb) : srgb('#e4f1ee'), rgb ? strength : Math.min(1, strength * 4));
    return physical(Object.assign({ color: tint, metalness: 0, roughness: 0.02, transmission: 1, ior: 1.5, thickness: 0.012,
                                    specularIntensity: 1, attenuationColor: tint, attenuationDistance: 0.5 }, extra));
}

// The named materials: the automatic ones use them, and so can scene code and op=material (sf.preset(name)).
// Card THREE-MAT3: the library grew to the groups of src/core/MaterialLibrary.cpp (the same ids and order; the panel's
// balls are drawn from that table). Patterns at real size from T above; brushed metal by its roughness map, not anisotropy
// (anisotropy follows the UVs' direction, which turns at every edge of a round object).
export const presets = {
    // Glass
    'clear glass': () => glass(null, 0),
    'glass': () => glass(null),
    'low-iron glass': () => glass(null, 0, { ior: 1.52, thickness: 0.01 }),
    'green glass': () => glass([0.48, 0.72, 0.58], 0.8, { attenuationDistance: 0.15 }),
    'grey glass': () => glass([0.32, 0.34, 0.35], 1, { attenuationDistance: 0.06 }),
    'bronze glass': () => glass([0.42, 0.3, 0.2], 1, { attenuationDistance: 0.06 }),
    'tinted glass': () => glass([0.25, 0.42, 0.45], 1, { attenuationDistance: 0.05 }),
    'reflective glass': () => physical({ color: srgb('#9fb1ba'), metalness: 0.85, roughness: 0.04, transmission: 0.15, ior: 1.5, thickness: 0.012 }),
    'fritted glass': () => glass(null, 0.5, { roughness: 1, ...T.dots('frit', 0.006, 0.0022, true) }),
    'frosted glass': () => glass(null, 0, { roughness: 0.45 }),
    'channel glass': () => glass([0.8, 0.92, 0.86], 0.5, { roughness: 1, ...T.stripes('channel', 0.262, 0.03, 'v', 0.25, 0.55, true) }),
    'glass block': () => glass([0.85, 0.95, 0.95], 0.4, { roughness: 0.15, transmission: 0.75, ...T.grid('glassblock', { w: 0.19, h: 0.19, joint: 0.01, offset: 0, vary: 0.05, jointShade: 0.55 }) }),
    // Metal
    'steel': () => physical({ color: srgb('#c9ccd0'), metalness: 1, roughness: 0.28 }),
    'brushed steel': () => physical({ color: srgb('#c9ccd0'), metalness: 1, roughness: 1, ...textures.brushed() }),
    'polished metal': () => physical({ color: srgb('#e3e4e6'), metalness: 1, roughness: 0.06 }),
    'stainless steel': () => physical({ color: srgb('#d4d6d9'), metalness: 1, roughness: 0.18 }),
    'brushed stainless steel': () => physical({ color: srgb('#d4d6d9'), metalness: 1, roughness: 0.9, ...textures.brushed() }),
    'mirror stainless steel': () => physical({ color: srgb('#e6e8ea'), metalness: 1, roughness: 0.02 }),
    'aluminium': () => physical({ color: srgb('#d7dadd'), metalness: 1, roughness: 0.32 }),
    'anodised aluminium': () => physical({ color: srgb('#c4c6c8'), metalness: 1, roughness: 0.36 }),
    'black anodised aluminium': () => physical({ color: srgb('#2b2c2e'), metalness: 1, roughness: 0.38 }),
    'champagne anodised aluminium': () => physical({ color: srgb('#c9b48e'), metalness: 1, roughness: 0.34 }),
    'powder coat white': () => physical({ color: srgb('#efefeb'), roughness: 0.45, clearcoat: 0.15, clearcoatRoughness: 0.4 }),
    'powder coat grey': () => physical({ color: srgb('#5b5f64'), roughness: 0.45, clearcoat: 0.15, clearcoatRoughness: 0.4 }),
    'powder coat black': () => physical({ color: srgb('#1e1f21'), roughness: 0.45, clearcoat: 0.15, clearcoatRoughness: 0.4 }),
    'dark metal': () => physical({ color: srgb('#3e4246'), metalness: 0.8, roughness: 0.4 }),
    'corten steel': () => standard({ color: srgb('#ffffff'), metalness: 0.25, roughness: 0.85, ...T.paint('corten', ['#5e2c17', '#8a4a2b', '#a65e33', '#6f3a22'], 1.2) }),
    'zinc': () => physical({ color: srgb('#8e9499'), metalness: 0.9, roughness: 0.5, ...T.noise('zinc', 1.5, 0.85, 1, false) }),
    'copper': () => physical({ color: srgb('#d48a62'), metalness: 1, roughness: 0.25 }),
    'copper patina': () => standard({ color: srgb('#ffffff'), metalness: 0.15, roughness: 0.7, ...T.paint('patina', ['#4f8f78', '#7cb39b', '#93c2ad', '#5d7b5c'], 1.5) }),
    'bronze': () => physical({ color: srgb('#a8714a'), metalness: 1, roughness: 0.35 }),
    'brass': () => physical({ color: srgb('#d6b25e'), metalness: 1, roughness: 0.22 }),
    'gold': () => physical({ color: srgb('#f2c96b'), metalness: 1, roughness: 0.15 }),
    'titanium': () => physical({ color: srgb('#9b9da1'), metalness: 1, roughness: 0.3 }),
    'galvanised steel': () => physical({ color: srgb('#aeb2b5'), metalness: 0.9, roughness: 0.45, ...T.speckle('spangle', 0.4, 0.82, 1, 0.02) }),
    'perforated metal': () => physical({ color: srgb('#c2c5c8'), metalness: 1, roughness: 0.4, alphaTest: 0.5, ...T.dots('perforated', 0.02, 0.0065, false) }),
    'expanded metal mesh': () => physical({ color: srgb('#9ea1a4'), metalness: 1, roughness: 0.45, alphaTest: 0.5, ...T.diamond('expanded', 0.06, 0.03) }),
    'corrugated metal': () => physical({ color: srgb('#ffffff'), metalness: 0.9, roughness: 0.4, ...T.stripes('corrugated', 0.076, 0.038, 'v', 0.62, 0.82, false, true) }),
    // Concrete
    'concrete': () => standard({ color: srgb('#c4bfb6'), roughness: 0.92, ...textures.concrete() }),
    'smooth concrete': () => standard({ color: srgb('#cfcbc4'), roughness: 0.7, ...T.noise('smoothconcrete', 2.4, 0.88, 1, true) }),
    'board-formed concrete': () => standard({ color: srgb('#bdb8af'), roughness: 0.85, ...T.boards('boardformed', 0.15, 2.4, 0.004, 0.86, true) }),
    'polished concrete': () => physical({ color: srgb('#b8b5af'), roughness: 0.25, clearcoat: 0.35, clearcoatRoughness: 0.2, ...T.speckle('polishedconcrete', 0.12, 0.78, 1, 0.003) }),
    'precast concrete': () => standard({ color: srgb('#d8d4cc'), roughness: 0.75, ...T.noise('precast', 3, 0.92, 1, true) }),
    'exposed aggregate concrete': () => standard({ color: srgb('#bcb2a3'), roughness: 0.9, ...T.speckle('aggregate', 0.6, 0.55, 1, 0.006) }),
    'grc': () => standard({ color: srgb('#e6e2da'), roughness: 0.7, ...T.noise('grc', 1.2, 0.92, 1, true) }),
    // Stone
    'stone': () => standard({ color: srgb('#d9d2c4'), roughness: 0.65, ...textures.stone() }),
    'marble': () => physical({ color: srgb('#f0ede8'), roughness: 0.18, clearcoat: 0.3, ...textures.stone() }),
    'veined white marble': () => physical({ color: srgb('#f3f2ef'), roughness: 0.15, clearcoat: 0.4, ...T.veins('veined', 1.2, 0.55) }),
    'travertine': () => standard({ color: srgb('#d8c9ac'), roughness: 0.6, ...T.travertine('travertine', 0.8) }),
    'limestone': () => standard({ color: srgb('#e0d8c6'), roughness: 0.7, ...T.noise('limestone', 1.2, 0.86, 1, true) }),
    'light granite': () => standard({ color: srgb('#cbc7c2'), roughness: 0.45, ...T.speckle('granitelight', 0.5, 0.45, 1, 0.004) }),
    'dark granite': () => physical({ color: srgb('#4a494a'), roughness: 0.3, clearcoat: 0.2, ...T.speckle('granitedark', 0.45, 0.45, 1, 0.004) }),
    'slate': () => standard({ color: srgb('#4b4f53'), roughness: 0.7, ...T.slate('slate', 1) }),
    'terrazzo': () => physical({ color: srgb('#ffffff'), roughness: 0.3, clearcoat: 0.3, ...T.terrazzo('terrazzo', 0.6) }),
    'basalt': () => standard({ color: srgb('#3a3a3c'), roughness: 0.8, ...T.speckle('basalt', 0.25, 0.7, 1, 0.002) }),
    // Wood
    'wood': () => standard({ color: srgb('#b07d4f'), roughness: 0.62, ...textures.wood() }),
    'oak': () => standard({ color: srgb('#c49b6d'), roughness: 0.6, ...textures.wood() }),
    'walnut': () => standard({ color: srgb('#6b4a33'), roughness: 0.5, ...textures.wood() }),
    'larch': () => standard({ color: srgb('#c8955c'), roughness: 0.7, ...textures.wood() }),
    'cedar': () => standard({ color: srgb('#b9774a'), roughness: 0.7, ...textures.wood() }),
    'charred timber': () => standard({ color: srgb('#2a2726'), roughness: 0.9, ...T.grid('charred', { w: 0.05, h: 0.022, joint: 0.004, offset: 0.37, vary: 0.45, jointShade: 0.25, cols: 24, rows: 48 }) }),
    'bamboo': () => standard({ color: srgb('#d3b37b'), roughness: 0.55, ...T.boards('bamboo', 0.02, 0.5, 0.0015, 0.8, true) }),
    'plywood': () => standard({ color: srgb('#dcc296'), roughness: 0.65, ...textures.wood() }),
    'clt': () => standard({ color: srgb('#ddc398'), roughness: 0.68, ...T.boards('clt', 0.16, 3, 0.0015, 0.9, true) }),
    'teak decking': () => standard({ color: srgb('#9a6a43'), roughness: 0.6, ...T.boards('teak', 0.145, 1.8, 0.008, 0.25, true) }),
    // Masonry & tile
    'brick': () => standard({ color: srgb('#b0583a'), roughness: 0.88, ...textures.brick() }),
    'red brick': () => standard({ color: srgb('#a3482f'), roughness: 0.88, ...textures.brick() }),
    'white brick': () => standard({ color: srgb('#e7e1d5'), roughness: 0.85, ...textures.brick() }),
    'grey brick': () => standard({ color: srgb('#8d8a86'), roughness: 0.88, ...textures.brick() }),
    'dark brick': () => standard({ color: srgb('#433a34'), roughness: 0.85, ...textures.brick() }),
    'clay tile': () => standard({ color: srgb('#b8653f'), roughness: 0.75, ...T.grid('claytile', { w: 0.3, h: 0.3, joint: 0.006, offset: 0, vary: 0.2, jointShade: 0.9 }) }),
    'ceramic tile': () => physical({ color: srgb('#ebe9e4'), roughness: 0.3, clearcoat: 0.2, ...T.grid('ceramictile', { w: 0.3, h: 0.3, joint: 0.003, offset: 0, vary: 0.03, jointShade: 0.75 }) }),
    'glazed tile': () => physical({ color: srgb('#2f6f8f'), roughness: 0.08, clearcoat: 0.8, ...T.grid('glazedtile', { w: 0.1, h: 0.1, joint: 0.003, offset: 0, vary: 0.15, jointShade: 1.6 }) }),
    // Plaster & paint
    'plaster': () => standard({ color: srgb('#ece9e2'), roughness: 0.85 }),
    'lime plaster': () => standard({ color: srgb('#e9e3d6'), roughness: 0.9, ...T.noise('lime', 1.6, 0.88, 1, true) }),
    'stucco': () => standard({ color: srgb('#e4dccb'), roughness: 0.95, ...T.speckle('stucco', 0.7, 0.8, 1, 0.002) }),
    'microcement': () => standard({ color: srgb('#c9c4bc'), roughness: 0.5, ...T.noise('microcement', 2, 0.82, 1, true) }),
    'matte paint': () => standard({ color: srgb('#f2f1ee'), roughness: 0.9 }),
    'gloss paint': () => physical({ color: srgb('#f2f1ee'), roughness: 0.15, clearcoat: 0.8, clearcoatRoughness: 0.05 }),
    // Roofing
    'roof': () => standard({ color: srgb('#5d6166'), roughness: 0.72 }),
    'clay roof tile': () => standard({ color: srgb('#a9532f'), roughness: 0.75, ...T.grid('rooftile', { w: 0.2, h: 0.32, joint: 0.012, offset: 0.5, vary: 0.3, jointShade: 0.45 }) }),
    'standing seam metal': () => physical({ color: srgb('#ffffff'), metalness: 0.8, roughness: 0.4, ...T.stripes('standingseam', 0.5, 0.012, 'v', 0.5, 0.54, false) }),
    'green roof': () => standard({ color: srgb('#ffffff'), roughness: 0.95, ...T.paint('greenroof', ['#3e5a26', '#5b7a3a', '#7b9046', '#8c7c4a'], 0.8) }),
    'gravel roof': () => standard({ color: srgb('#a39d93'), roughness: 0.95, ...T.speckle('gravelroof', 0.9, 0.5, 1, 0.008) }),
    'slate roof': () => standard({ color: srgb('#44484c'), roughness: 0.65, ...T.grid('slateroof', { w: 0.3, h: 0.2, joint: 0.008, offset: 0.5, vary: 0.25, jointShade: 0.5 }) }),
    // Ground & landscape
    'asphalt': () => standard({ color: srgb('#3b3c3e'), roughness: 0.9, ...T.speckle('asphalt', 0.5, 0.6, 1, 0.003) }),
    'concrete pavers': () => standard({ color: srgb('#b4afa6'), roughness: 0.85, ...T.grid('pavers', { w: 0.6, h: 0.3, joint: 0.006, offset: 0.5, vary: 0.12, jointShade: 0.6 }) }),
    'granite setts': () => standard({ color: srgb('#78787b'), roughness: 0.75, ...T.grid('setts', { w: 0.1, h: 0.1, joint: 0.012, offset: 0.5, vary: 0.35, jointShade: 0.45 }) }),
    'grass': () => standard({ color: srgb('#ffffff'), roughness: 0.95, ...T.paint('grass', ['#3f6b25', '#5e8a3a', '#6f9a42', '#4c7a2e'], 0.6) }),
    'gravel': () => standard({ color: srgb('#b3aa9a'), roughness: 0.95, ...T.speckle('gravel', 0.95, 0.45, 1, 0.01) }),
    'sand': () => standard({ color: srgb('#d9c8a1'), roughness: 0.95, ...T.noise('sand', 2, 0.85, 1, true) }),
    'soil': () => standard({ color: srgb('#5c4735'), roughness: 0.98, ...T.noise('soil', 1, 0.7, 1, true) }),
    'snow': () => physical({ color: srgb('#f4f6f8'), roughness: 0.6, sheen: 0.5, sheenColor: srgb('#ffffff'), ...T.noise('snow', 3, 0.92, 1, true) }),
    // Water
    'water': () => physical({ color: srgb('#3f8a94'), metalness: 0, roughness: 0.04, transmission: 0.7, ior: 1.33, thickness: 0.8, attenuationColor: srgb('#1f5f68'), attenuationDistance: 1.5 }),
    'pool water': () => physical({ color: srgb('#7fd2e0'), metalness: 0, roughness: 0.03, transmission: 0.85, ior: 1.33, thickness: 1.2, attenuationColor: srgb('#2aa3bd'), attenuationDistance: 2.5 }),
    'sea water': () => physical({ color: srgb('#2d5c6b'), metalness: 0, roughness: 0.06, transmission: 0.4, ior: 1.33, thickness: 2, attenuationColor: srgb('#143d48'), attenuationDistance: 1 }),
    // Plastics & membranes
    'plastic': () => physical({ color: srgb('#eeeeee'), roughness: 0.35, clearcoat: 0.4 }),
    'acrylic': () => physical({ color: srgb('#ffffff'), roughness: 0.02, transmission: 0.95, ior: 1.49, thickness: 0.01 }),
    'twin-wall polycarbonate': () => physical({ color: srgb('#f2f6f6'), roughness: 1, transmission: 0.6, ior: 1.58, thickness: 0.016, ...T.stripes('twinwall', 0.011, 0.0012, 'v', 0.2, 0.45, true) }),
    'etfe cushion': () => physical({ color: srgb('#eef6fa'), roughness: 0.08, transmission: 0.85, ior: 1.4, thickness: 0.002, clearcoat: 1, clearcoatRoughness: 0.05 }),
    'ptfe membrane': () => physical({ color: srgb('#f5f3ee'), roughness: 0.6, transmission: 0.3, thickness: 0.001, sheen: 0.3, sheenColor: srgb('#ffffff') }),
    'rubber': () => standard({ color: srgb('#26282a'), roughness: 0.95 }),
    'epdm': () => standard({ color: srgb('#202123'), roughness: 0.9, ...T.noise('epdm', 2, 0.9, 1, false) }),
    // Light
    'light': () => standard({ color: srgb('#fff4e0'), emissive: srgb('#fff1d6'), emissiveIntensity: 3, roughness: 0.5 }),
    'warm light': () => standard({ color: srgb('#ffd9a0'), emissive: srgb('#ffc477'), emissiveIntensity: 3, roughness: 0.5 }),
    'cool light': () => standard({ color: srgb('#e4ecff'), emissive: srgb('#dbe6ff'), emissiveIntensity: 3, roughness: 0.5 }),
    'led strip': () => standard({ color: srgb('#ffffff'), emissive: srgb('#ffffff'), emissiveIntensity: 6, roughness: 0.4 }),
    'neon': () => standard({ color: srgb('#ff4fa0'), emissive: srgb('#ff3d96'), emissiveIntensity: 5, roughness: 0.4 }),
};
// Card UVMAT, batch 2: the materials whose picture has colours of its own (rust, patina, terrazzo chips, grass), with the
// colour the Materials panel writes on an object for them (src/core/MaterialLibrary.cpp). While an object still has that
// colour the picture shows as it is; a colour the user changed tints it. (Before: the panel's colour always multiplied
// the picture, and rust on rust came out nearly black.) tools/eval/pattern_compare.mjs checks this list against the C++.
export const ownColours = { 'corten steel': '#8a4a2b', 'copper patina': '#6fa58f', 'terrazzo': '#e4e0d8', 'green roof': '#5b7a3a', 'grass': '#5e8a3a' };
export function preset(name) {
    const make = presets[String(name).trim().toLowerCase()];
    if (!make) throw new Error(`sf.preset: no material "${name}"; there are ${Object.keys(presets).join(', ')}`);
    const m = make();
    m.name = String(name).trim().toLowerCase();
    return m;
}

// ---------------------------------------------------------------- the automatic choice
// Words in the object's name or layer path, first match wins (so 钢筋混凝土 is concrete and 钢化玻璃 glass). Latin-script
// words (English, and the usual Italian, French, German and Spanish ones: models come named in many languages) stand
// alone, not inside other words; Chinese ones anywhere.
// 2026-12-24 (docs/commands/feedback_0_4_0.md): a row is [rule, a material's own words, the same in Chinese, words for
// what a part is, the same in Chinese]. A material's own word (oak, glass, steel) says what the part is made of; a word
// for what it is (floor, wall, pool, lamp, railing) only suggests it. So a material's word anywhere in the name or the
// layers wins over a word for what the part is ("oak floor" was concrete, a pool's mosaic water), and a choice made
// only from what the part is is marked a guess, which op=materials lists for an AI client to check.
const WORDS = [
    // Card THREE-MAT3: words that name one of the library's materials outright, before the general ones.
    ['etfe', ['etfe'], ['气枕']],
    ['ptfe', ['ptfe', 'tensile membrane', 'membrane roof'], ['膜结构', '张拉膜']],
    ['polycarbonate', ['polycarbonate', 'twinwall', 'twin-wall'], ['阳光板', '聚碳酸酯']],
    ['corten', ['corten', 'cor-ten', 'weathering steel', 'weathering'], ['耐候钢']],
    ['patina', ['patina', 'verdigris'], ['铜绿']],
    ['perforated', ['perforated', 'perforato', 'lochblech'], ['冲孔']],
    ['galvanised', ['galvanised', 'galvanized', 'zincato'], ['镀锌']],
    ['zinc', ['zinc', 'zinco', 'zink'], ['锌']],
    ['titanium', ['titanium', 'titanio'], ['钛']],
    ['charred', ['charred', 'yakisugi', 'shou-sugi-ban'], ['碳化木', '炭化木']],
    ['travertine', ['travertine', 'travertino'], ['洞石']],
    ['terrazzo', ['terrazzo'], ['水磨石']],
    ['grass', ['grass', 'lawn', 'turf', 'prato'], ['草地', '草坪']],
    ['asphalt', ['asphalt', 'tarmac', 'asfalto'], ['沥青']],
    ['gravel', ['gravel', 'ghiaia'], ['砾石', '碎石']],
    ['snow', ['snow', 'neve'], ['积雪']],
    // 2026-12-24: a pool's mosaic, tilework, a beach and a teak deck have materials in the library; they were water,
    // roof tiles, the object's colour and concrete.
    ['mosaic', ['mosaic', 'mosaics', 'mosaico'], ['马赛克']],
    ['ceramic', ['ceramic', 'ceramics', 'porcelain', 'ceramica', 'gres'], ['瓷砖', '陶瓷', '地砖']],
    ['sand', ['sand', 'sabbia', 'sable'], ['沙滩', '沙地'], ['beach', 'spiaggia', 'plage']],
    ['teak', ['teak', 'decking'], ['柚木']],
    ['frosted', ['frosted', 'satin', 'satinato', 'satinata', 'sandblasted', 'opaline', 'milchglas', 'depoli'], ['磨砂', '毛玻璃']],
    ['glass', ['glass', 'glazing', 'glazed', 'pane', 'panes', 'pvb', 'interlayer', 'vetro', 'vetri', 'verre', 'glas', 'vidrio', 'cristal'], ['玻璃']],
    ['concrete', ['concrete', 'cement', 'calcestruzzo', 'cemento', 'beton', 'béton', 'hormigon', 'hormigón'], ['混凝土', '水泥'],
     ['slab', 'slabs', 'core', 'cores', 'column', 'columns', 'beam', 'beams', 'floor', 'floors', 'foundation', 'stair', 'stairs'],
     ['楼板', '柱', '梁', '基础', '核心筒', '楼梯']],
    ['water', ['water', 'acqua', 'eau', 'wasser', 'agua'], ['水面', '水'], ['pool', 'lake', 'river', 'sea'], ['水池', '湖', '河', '海']],
    ['light', ['emissive', 'neon', 'led'], ['发光'], ['light', 'lights', 'lamp', 'lamps', 'luce', 'luci', 'lumiere', 'lumière', 'licht', 'luz'], ['灯']],
    ['rubber', ['rubber', 'epdm', 'gasket', 'gaskets', 'seal', 'sealant', 'guarnizione', 'guarnizioni', 'sigillante'], ['橡胶', '密封']],
    ['brick', ['brick', 'bricks', 'masonry', 'mattone', 'mattoni', 'laterizio', 'brique', 'ziegel', 'ladrillo'], ['砖']],
    ['stone', ['stone', 'marble', 'granite', 'travertine', 'limestone', 'trachyte', 'pietra', 'marmo', 'granito', 'travertino', 'trachite',
               'pierre', 'marbre', 'stein', 'marmor', 'piedra', 'marmol', 'mármol'], ['石', '大理石', '花岗岩']],
    ['wood', ['wood', 'wooden', 'timber', 'oak', 'walnut', 'bamboo', 'legno', 'bois', 'holz', 'madera'], ['木', '竹']],
    ['bronze', ['bronze', 'bronzo', 'bronce'], ['青铜']],
    ['copper', ['copper', 'rame', 'cuivre', 'kupfer', 'cobre'], ['铜']],
    ['brass', ['brass', 'gold', 'ottone', 'laiton', 'messing', 'laton', 'latón'], ['黄铜', '金']],
    ['aluminium', ['aluminium', 'aluminum', 'alu', 'alluminio'], ['铝']],
    ['steel', ['steel', 'stainless', 'metal', 'iron', 'chrome', 'inox', 'acciaio', 'ferro', 'acier', 'stahl', 'edelstahl', 'acero', 'metallo'],
     ['不锈钢', '钢', '铁', '金属'], ['railing', 'railings', 'handrail', 'cable', 'cables'], ['栏杆', '扶手', '索']],
    ['frame', [], [], ['frame', 'frames', 'mullion', 'mullions', 'transom', 'telaio', 'telai'], ['窗框', '框', '竖梃']],
    ['roof', [], ['瓦'], ['roof', 'roofs', 'tile', 'tiles', 'tetto', 'copertura'], ['屋顶', '屋面']],
    ['plaster', ['plaster', 'render', 'intonaco'], ['抹灰', '涂料'], ['wall', 'walls', 'partition', 'partitions'], ['墙']],
];
const wordTest = (en, zh) => (en.length || zh.length
    ? new RegExp([en.length ? `(?:^|[^a-zà-ÿ])(?:${en.join('|')})(?:[^a-zà-ÿ]|$)` : '', zh.join('|')].filter(Boolean).join('|'))
    : null);
const wordRules = WORDS.map(([rule, en, zh]) => ({ rule, test: wordTest(en, zh || []) })).filter((w) => w.test);
const partRules = WORDS.map(([rule, , , en = [], zh = []]) => ({ rule, test: wordTest(en, zh) })).filter((w) => w.test);
// Sophicfire's building pieces (src/core/arch: kindName).
const KINDS = {
    wall: 'plaster', slab: 'concrete', column: 'concrete', beam: 'concrete', stair: 'concrete', roof: 'roof',
    railing: 'steel', door: 'wood', window: 'frame', curtain_wall: 'frame',
};
export const ruleMaterial = {
    etfe: 'etfe cushion', ptfe: 'ptfe membrane', polycarbonate: 'twin-wall polycarbonate', corten: 'corten steel', patina: 'copper patina',
    perforated: 'perforated metal', galvanised: 'galvanised steel', zinc: 'zinc', titanium: 'titanium', charred: 'charred timber',
    travertine: 'travertine', terrazzo: 'terrazzo', grass: 'grass', asphalt: 'asphalt', gravel: 'gravel', snow: 'snow',
    mosaic: 'glazed tile', ceramic: 'ceramic tile', sand: 'sand', teak: 'teak decking',
    frosted: 'frosted glass', rubber: 'rubber', bronze: 'bronze', glass: 'glass', concrete: 'concrete', water: 'water', light: 'light', brick: 'brick', stone: 'stone', wood: 'wood',
    copper: 'copper', brass: 'brass', aluminium: 'aluminium', steel: 'steel', frame: 'dark metal', roof: 'roof', plaster: 'plaster',
};

// The automatic choice for one part: {rule, why, key} or null (its colour material). info: {name, layer, archKind,
// opacity, metallic, color (linear rgb), pane}.
const wordCache = new Map(), partCache = new Map();
function ruleIn(rules, cache, text) {
    if (!text) return null;
    if (cache.has(text)) return cache.get(text);
    const t = text.toLowerCase();
    let r = null;
    for (const w of rules) if (w.test.test(t)) { r = w.rule; break; }
    cache.set(text, r);
    return r;
}
const wordRule = (text) => ruleIn(wordRules, wordCache, text);   // a material's own word
const partRule = (text) => ruleIn(partRules, partCache, text);   // a word for what the part is
// The choice: {rule, why, key} and, when it was made only from what the part is (not from a material's word), guess:
// true. In order: the glass of a window; a material's word in the name, then in the layers (the part's own layer first);
// a building piece's kind; a word for what the part is, in the name, then in the layers; its opacity; its metallic.
export function autoChoice(info) {
    const hex = info.hex || '';
    if (info.pane) return { rule: 'glass', why: `the glass of a ${info.archKind.replace('_', ' ')}`, key: 'a:glass' };
    // A dark object is not glass whatever its name says ("glass support", "Appoggio vetro"): glass is drawn light.
    // 2026-12-24 (docs/commands/feedback_0_4_0.md): but plain black is Sophicfire's default layer, an object that was
    // given no colour at all, and then its name is believed: a model made through MCP is mostly such objects, and
    // every "glass ..." in it was drawn as concrete.
    const none = info.rgb255 && Math.max(info.rgb255[0], info.rgb255[1], info.rgb255[2]) <= 2;
    const dark = info.rgb255 && !none && info.rgb255[0] * 0.2126 + info.rgb255[1] * 0.7152 + info.rgb255[2] * 0.0722 < 80;
    const ok = (r) => r && !(dark && (r === 'glass' || r === 'frosted'));
    const segs = (info.layer || '').split('::');
    const byName = wordRule(info.name);
    if (ok(byName)) return { rule: byName, why: `"${info.name}" in its name`, key: 'a:' + byName };
    // The layer's own name first, then its parents'.
    for (let i = segs.length - 1; i >= 0; --i) {
        const r = wordRule(segs[i]);
        if (ok(r)) return { rule: r, why: `layer "${info.layer}"`, key: 'a:' + r };
    }
    if (info.archKind && KINDS[info.archKind])
        return { rule: KINDS[info.archKind], why: `a ${info.archKind.replace('_', ' ')} (building piece), no material named`, key: 'a:' + KINDS[info.archKind], guess: true };
    const partName = partRule(info.name);
    if (ok(partName)) return { rule: partName, why: `"${info.name}" in its name says what it is, not what it is made of`, key: 'a:' + partName, guess: true };
    for (let i = segs.length - 1; i >= 0; --i) {
        const r = partRule(segs[i]);
        if (ok(r)) return { rule: r, why: `layer "${info.layer}" says what it is, not what it is made of`, key: 'a:' + r, guess: true };
    }
    if (info.opacity < 0.999) return { rule: 'tinted', why: `its opacity ${info.opacity.toFixed(2)}`, key: `a:tinted:${hex}` };
    if (info.metallic >= 0.5) return { rule: 'metal', why: `its metallic ${info.metallic.toFixed(2)}`, key: `a:metal:${hex}` };
    return null;
}
export function autoMaterial(choice, info) {
    if (choice.rule === 'tinted') return glass(info.color, 0.6);
    if (choice.rule === 'metal') return physical({ color: linear(info.color), metalness: 1, roughness: Math.min(0.5, info.roughness) });
    return preset(ruleMaterial[choice.rule] || 'plaster');
}

// ---------------------------------------------------------------- which objects (sf.material's match)
function layerMatches(path, want) {
    const p = (path || '').toLowerCase();
    if (want.includes('::')) return p === want || p.startsWith(want + '::');
    return p.split('::').includes(want);
}
function rgbOf(c) {
    if (Array.isArray(c)) return c.map(Number);
    const s = String(c).trim().replace('#', '');
    if (!/^[0-9a-f]{6}$/i.test(s)) throw new Error(`sf.material: color "${c}" is not #rrggbb or [r, g, b] (0..255)`);
    return [0, 2, 4].map((i) => parseInt(s.slice(i, i + 2), 16));
}
const text = (v) => String(v).trim().toLowerCase();
// A test info => bool for `match`: a string (layer name or path, object name, or building kind), {layer}, {name},
// {kind}, {color, tolerance}, {ids}, {userText: {key: value}} (all given must hold), or a function(info).
export function matcherOf(match) {
    if (typeof match === 'function') return match;
    if (typeof match === 'string') {
        const s = text(match);
        return (i) => layerMatches(i.layer, s) || text(i.name || '') === s || (i.archKind || '') === s.replace(' ', '_');
    }
    if (match && typeof match === 'object' && !Array.isArray(match)) {
        const tests = [];
        if (match.layer !== undefined) { const s = text(match.layer); tests.push((i) => layerMatches(i.layer, s)); }
        if (match.name !== undefined) {
            if (match.name instanceof RegExp) tests.push((i) => match.name.test(i.name || ''));
            else { const s = text(match.name); tests.push((i) => text(i.name || '') === s); }
        }
        if (match.kind !== undefined) { const s = text(match.kind).replace(' ', '_'); tests.push((i) => (i.archKind || '') === s); }
        if (match.color !== undefined) {
            const want = rgbOf(match.color), tol = match.tolerance === undefined ? 12 : Number(match.tolerance);
            tests.push((i) => i.rgb255.every((v, k) => Math.abs(v - want[k]) <= tol));
        }
        if (match.ids !== undefined) { const ids = new Set([].concat(match.ids).map(Number)); tests.push((i) => ids.has(i.id)); }
        if (match.userText !== undefined)
            for (const [k, v] of Object.entries(match.userText)) tests.push((i) => i.userText && String(i.userText[k]) === String(v));
        if (!tests.length) throw new Error('sf.material: the match object needs layer, name, kind, color, ids or userText');
        return (i) => tests.every((t) => t(i));
    }
    throw new Error('sf.material: match is a string (layer, name or kind), {layer | name | kind | color | ids | userText}, or a function (info) => bool');
}
export function describeMatch(match) {
    if (typeof match === 'function') return 'a function';
    if (typeof match === 'string') return JSON.stringify(match);
    try { return JSON.stringify(match, (k, v) => (v instanceof RegExp ? String(v) : v)); } catch (e) { return 'an object'; }
}

// What a material is, for op=materials: its type and the values that matter.
export function describeMaterial(m) {
    const d = { type: m.type };
    if (m.name) d.name = m.name;
    if (m.color) d.color = '#' + m.color.getHexString();
    for (const k of ['metalness', 'roughness', 'transmission', 'ior', 'thickness', 'clearcoat', 'sheen', 'iridescence', 'anisotropy', 'opacity'])
        if (typeof m[k] === 'number' && (m[k] !== 0 || k === 'roughness' || k === 'metalness') && !(k === 'opacity' && m[k] === 1) &&
            !((k === 'ior' || k === 'thickness') && !(m.transmission > 0))) d[k] = Math.round(m[k] * 1000) / 1000;
    if (m.emissive && m.emissiveIntensity && m.emissive.getHex()) d.emissive = '#' + m.emissive.getHexString();
    // A texture: its tile in metres on the surface (card THREE-TEX), and whether its image has come.
    for (const k of ['map', 'roughnessMap', 'normalMap', 'bumpMap', 'aoMap'])
        if (m[k]) d[k] = m[k].repeat && m[k].repeat.x ? `tile ${+(1 / m[k].repeat.x).toFixed(3)} x ${+(1 / m[k].repeat.y).toFixed(3)} m${m[k].image ? '' : ' (image not loaded)'}` : true;
    return d;
}

// Glass inside a window or a curtain wall: its thin panes (one side 3 cm or less, the next 15 cm or more), told apart
// from the frame by joining the part's triangles where they meet. Returns [panes, rest] as index lists, or null.
export function splitPanes(position, index) {
    const nv = position.length / 3, rep = new Int32Array(nv), seen = new Map();
    for (let v = 0; v < nv; ++v) {
        const k = `${Math.round(position[3 * v] * 2e4)},${Math.round(position[3 * v + 1] * 2e4)},${Math.round(position[3 * v + 2] * 2e4)}`;
        const r = seen.get(k);
        if (r === undefined) { seen.set(k, v); rep[v] = v; } else rep[v] = r;
    }
    const parent = new Int32Array(nv).map((_, i) => i);
    const find = (a) => { while (parent[a] !== a) a = parent[a] = parent[parent[a]]; return a; };
    const nt = index.length / 3;
    for (let t = 0; t < nt; ++t) {
        const a = find(rep[index[3 * t]]), b = find(rep[index[3 * t + 1]]), c = find(rep[index[3 * t + 2]]);
        parent[b] = a; parent[find(c)] = find(a);
    }
    const boxes = new Map();
    for (let v = 0; v < nv; ++v) {
        const r = find(rep[v]);
        let b = boxes.get(r);
        if (!b) boxes.set(r, (b = [Infinity, Infinity, Infinity, -Infinity, -Infinity, -Infinity]));
        for (let k = 0; k < 3; ++k) { const x = position[3 * v + k]; if (x < b[k]) b[k] = x; if (x > b[k + 3]) b[k + 3] = x; }
    }
    const pane = new Map();
    for (const [r, b] of boxes) {
        const d = [b[3] - b[0], b[4] - b[1], b[5] - b[2]].sort((x, y) => x - y);
        pane.set(r, d[0] <= 0.03 && d[1] >= 0.15);
    }
    const a = [], o = [];
    for (let t = 0; t < nt; ++t) (pane.get(find(rep[index[3 * t]])) ? a : o).push(index[3 * t], index[3 * t + 1], index[3 * t + 2]);
    if (!a.length) return null;
    return [Uint32Array.from(a), Uint32Array.from(o)];
}
