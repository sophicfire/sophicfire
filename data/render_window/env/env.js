// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card ENV: the environment page. A render-window scene that says
//
//     export const renderer = 'environment';
//     export const environment = { terrain: { type: 'coast', shore: 70 }, daylight: { time: 17.5 }, ... };
//     terrain.modelSea: the model's own sea level (m, in the model) put on the real sea (a model with its own shore)
//
// is shown here: Sophicfire's model on the site of an environment built from Tidewater's systems (EnvApp). The host
// talks to this page as to runtime.js, through window.sfHost (status, camera, scene, live, picture and the video's
// frames); what an environment has no part for yet (physics, the presentation, walking) says so.
//
// The page's frame is the render window's: metres, y up, Sophicfire's north at -z. The model is moved so that its
// centre stands on the site's pad (the origin) at the pad's height; the camera Sophicfire sends is moved with it.

import { EnvApp } from './EnvApp.js';
import { GPU } from '/app/tidewater/src/engine/gpu/GPU.js';
import { parseGLB } from '/app/tidewater/src/engine/loaders/GLTF.js';
import { BufferGeometry, Float32BufferAttribute, Uint32BufferAttribute, Mesh, Matrix4, Quaternion, Vector3, Box3 } from '/app/tidewater/src/engine/index.js';
import { standard, physical } from '/app/tidewater/src/materials/Materials.js';
import { LAYERS } from '/app/tidewater/src/core/SceneRenderer.js';
import { FrameUniforms } from '/app/tidewater/src/engine/render/Frame.js';
import * as THREE from 'three';
import { Octree } from 'three/addons/math/Octree.js';
import { Capsule } from 'three/addons/math/Capsule.js';
import { createWalker } from '../walk.js';
import { createStopPlayer, sunOn } from '../show.js';
import { autoChoice, autoMaterial, preset, presets, ruleMaterial, splitPanes } from '../materials.js';
import { surfaceUv } from '../surface_uv.js';
import { Texture } from '/app/tidewater/src/engine/gpu/Texture.js';
import { generateMipmaps } from '/app/tidewater/src/engine/gpu/Mipmaps.js';
import { measureFrames } from './Measure.js';
import { Batches } from './Batches.js';

// An environment's parts and their defaults. Each part is an object; a part left out takes these.
export const ENV_DEFAULTS = {
    terrain: { type: 'coast', ground: 2.5, shore: 70, beach: 40, pad: 40, hills: 40, seed: 7, seaFacing: 180 },
    ocean: { on: true },
    // climate: 'tropical' (the island's own plants) or 'temperate' (no palms; oak, beech, maple, birch); season: a
    // temperate wood's ('summer', 'autumn', 'spring'); light: how light the trees' leaves are drawn (EnvApp.canopyLook)
    vegetation: { on: true, density: 0.6, climate: 'tropical', season: 'summer', light: 1.45 },
    atmosphere: { clouds: true },
    weather: { clouds: 0.49, fog: 0, wind: 7, windDir: 200, rain: 0, snow: 0 },
    daylight: { time: 16.2, azimuth: 0, speed: 0 },
    exposure: 0.55,
    renderScale: 1,
};

const post = (m) => {
    try {
        const t = JSON.stringify(m);
        if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.sf) window.webkit.messageHandlers.sf.postMessage(t);
        else if (window.chrome && window.chrome.webview) window.chrome.webview.postMessage(t);
    } catch (e) { /* not in Sophicfire */ }
};

// ---------------------------------------------------------------- the log (errors and warnings, as runtime.js keeps it)
const log = [];
let lastError = null;
const note = (level, text, source, line, column) => {
    const e = { level, text: String(text).slice(0, 2000), source: source || '', line: line || 0, column: column || 0, time: Date.now() };
    log.push(e);
    if (log.length > 200) log.shift();
    if (level === 'error') lastError = e;
    post({ type: 'log', entry: e });
};
// an error's message, then its stack (Safari's stack leaves the message out)
const errText = (e) => (e && e.stack ? (e.message && !e.stack.includes(e.message) ? e.message + '\n' : '') + e.stack : String(e));
for (const level of ['error', 'warn']) {
    const orig = console[level].bind(console);
    console[level] = (...args) => { orig(...args); note(level === 'warn' ? 'warning' : 'error', args.map((a) => (a && a.stack ? errText(a) : String(a))).join(' '), '', 0, 0); };
}
window.addEventListener('error', (ev) => note('error', ev.message, ev.filename, ev.lineno, ev.colno));
window.addEventListener('unhandledrejection', (ev) => note('error', errText(ev.reason), '', 0, 0));

const busy = document.getElementById('busy');
const say = (text) => { busy.textContent = text || ''; };
const failed = document.getElementById('failed');   // why there is no environment, in the middle of the window

// ---------------------------------------------------------------- state
let app = null;
let building = null;          // the promise of the environment being built
let built = false;
let envKey = '';              // the environment the page was built for (a different one loads the page again)
let sceneName = '';
let sceneError = null;
let follow = true;
let lastCamera = null;
let views = [];
let duration = 10;
const offset = new Vector3();  // added to the model and the camera: the model's centre on the pad
const parts = new Map();       // object id -> { version, file, name, meshes: [], triangles }
let batches = null;            // what is drawn of the parts' meshes: put together by material (Batches.js)
let modelBox = null;           // the model's box in the page's frame, before the offset
let loading = null;

const merge = (env) => {
    const out = {};
    for (const k of Object.keys(ENV_DEFAULTS)) {
        const d = ENV_DEFAULTS[k], v = env ? env[k] : undefined;
        out[k] = d && typeof d === 'object' ? Object.assign({}, d, v || {}) : v ?? d;
    }
    for (const k of Object.keys(env || {})) if (!(k in out)) out[k] = env[k];
    return out;
};

// ---------------------------------------------------------------- the model

// ---------------------------------------------------------------- materials (the render window's library)
// The same choice as the ordinary page (materials.js): a material picked in Sophicfire's Materials panel (the object's
// material.Name user text), else the automatic rules (building pieces, words in the name or the layer, opacity,
// metallic), else its colour. The three.js material that gives is turned into Tidewater's: colour, roughness,
// metalness, clearcoat, emission; its drawn textures (colour, roughness, holes) as the engine's own, laid in metres along
// the surface as on the ordinary page (2026-12-24, docs/commands/feedback_0_4_0.md: wood grain and mosaic did not show
// in an environment scene, so close views had to go back to an ordinary scene); glass as reflective, see-through glass
// (no refraction). Not here yet: the user's own images (material.Map ...) and normal maps.
const DROP = new Set(['sophicfire_id', 'uuid', 'layer', 'tags', 'url', 'arch_kind', 'face_names', 'block', 'cloner', 'name']);
const toSrgb = (c) => Math.round(255 * (c <= 0.0031308 ? 12.92 * c : 1.055 * Math.pow(c, 1 / 2.4) - 0.055));
function infoOf(gm, extras, pane) {
    const pbr = (gm && gm.pbrMetallicRoughness) || {};
    const c = pbr.baseColorFactor || [0.8, 0.8, 0.8, 1];
    const color = [c[0], c[1], c[2]];
    const rgb255 = color.map((v) => Math.max(0, Math.min(255, toSrgb(v))));
    const userText = {};
    for (const [k, v] of Object.entries(extras)) if (!DROP.has(k) && !k.startsWith('arch_')) userText[k] = v;
    return { name: extras.name || '', layer: extras.layer || '', userText, archKind: extras.arch_kind || '', pane: !!pane,
             color, rgb255, hex: '#' + rgb255.map((v) => v.toString(16).padStart(2, '0')).join(''),
             opacity: c[3] ?? 1, metallic: pbr.metallicFactor ?? 0, roughness: pbr.roughnessFactor ?? 0.8 };
}
function userKey(info, field) {
    const want = ['material.' + field, 'dnurbs.material.' + field];
    for (const [k, v] of Object.entries(info.userText || {})) if (want.includes(k.toLowerCase())) return String(v);
    return null;
}
// the three.js material the ordinary page would draw this part with, and why
function libraryMaterial(info) {
    const name = (userKey(info, 'name') || '').trim().toLowerCase();
    if (name && presets[name]) {
        const m = preset(name);
        const col = new THREE.Color().setRGB(info.color[0], info.color[1], info.color[2], THREE.LinearSRGBColorSpace);
        if (!m.emissive || m.emissive.getHex() === 0) m.color.copy(col);
        if (m.transmission > 0 && m.attenuationColor) m.attenuationColor.copy(col);
        const num = (f) => { const v = parseFloat(userKey(info, f)); return Number.isFinite(v) ? Math.min(1, Math.max(0, v)) : null; };
        if (num('roughness') !== null) m.roughness = num('roughness');
        if (num('metallic') !== null) m.metalness = num('metallic');
        if (num('opacity') !== null && num('opacity') < 0.99 && !(m.transmission > 0)) { m.transparent = true; m.opacity = num('opacity'); }
        return { m, why: 'panel', name };
    }
    const choice = autoChoice(info);
    if (choice) { const m = autoMaterial(choice, info); return { m, why: choice.why, name: ruleMaterial[choice.rule] || choice.rule, guess: !choice.guess ? null
                         : info.archKind && /building piece/.test(choice.why) ? `a ${info.archKind.replace('_', ' ')} with no material named`
                         : /in its name/.test(choice.why) ? 'a word in the name for what it is' : 'a word in the layer for what it is' }; }
    return null;
}
// the average colour of a drawn texture (linear), once per texture
const averages = new WeakMap();
function averageOf(tex) {
    if (!tex || !tex.image) return null;
    if (averages.has(tex)) return averages.get(tex);
    let out = null;
    try {
        const c = document.createElement('canvas');
        c.width = c.height = 16;
        const ctx = c.getContext('2d');
        ctx.drawImage(tex.image, 0, 0, 16, 16);
        const d = ctx.getImageData(0, 0, 16, 16).data;
        const acc = [0, 0, 0];
        for (let i = 0; i < d.length; i += 4) for (let k = 0; k < 3; k++) { const v = d[i + k] / 255; acc[k] += v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4); }
        out = acc.map((v) => v / 256);
    } catch (e) { /* no average: the colour alone */ }
    averages.set(tex, out);
    return out;
}
// A drawn texture (a canvas) or an image as the engine's texture with all its smaller levels, once for each image and
// colour space. three.js turns a canvas upside down when it uploads it (flipY); the rows are turned here the same way.
const engineTextures = new WeakMap();   // image -> { 'srgb' | 'linear' (+ ' flipped'): Texture or null }
const unfinished = [];                  // textures whose smaller levels are still to be made
function finishTextures() {
    if (!unfinished.length || !GPU.device) return;
    for (const t of unfinished.splice(0)) {
        try { t.getGPU(); generateMipmaps(t); } catch (err) { note('warning', `a material's texture has no smaller levels (${err && err.message ? err.message : err}): it may shimmer far away`); }
    }
}
function engineTexture(tex, colour) {
    const image = tex && tex.image;
    if (!image || !(image.width > 0) || !(image.height > 0)) return null;
    let e = engineTextures.get(image);
    if (!e) engineTextures.set(image, e = {});
    const k = (colour ? 'srgb' : 'linear') + (tex.flipY ? ' flipped' : '');
    if (k in e) return e[k];
    e[k] = null;
    try {
        const w = Math.min(2048, image.width), h = Math.min(2048, image.height);
        const c = document.createElement('canvas');
        c.width = w; c.height = h;
        const ctx = c.getContext('2d', { willReadFrequently: true });
        if (tex.flipY) { ctx.translate(0, h); ctx.scale(1, -1); }
        ctx.drawImage(image, 0, 0, w, h);
        const d = ctx.getImageData(0, 0, w, h).data;
        const t = new Texture({ label: 'library ' + k, width: w, height: h, format: colour ? 'rgba8unorm-srgb' : 'rgba8unorm', mips: true,
                                data: new Uint8Array(d.buffer, d.byteOffset, d.byteLength), sampler: 'aniso4Repeat' });
        // The model is read before the engine has its device, and the texture is made on the GPU when it is first
        // drawn: its smaller levels are made at the start of a frame (finishTextures), not here.
        unfinished.push(t);
        e[k] = t;
    } catch (err) { note('warning', `a material's texture could not be made (${err && err.message ? err.message : err}): its average colour is drawn`); }
    return e[k];
}
// three.js's placing of a texture (repeat, rotation, offset: texture.matrix) as two uniforms: uv' = (A.xy . uv, A.zw . uv) + B
function uvTransform(tex) {
    tex.updateMatrix();
    const e = tex.matrix.elements;
    return { a: [e[0], e[3], e[1], e[4]], b: [e[6], e[7]] };
}
// The maps of a library material that an environment scene draws: what to give the engine's material (textures,
// uniforms, the surface's code), or null when it has none. `map` multiplies the colour, `roughnessMap` the roughness
// (its green, as three.js reads it), `alphaMap` cuts holes (perforated metal).
function mapsOf(m) {
    const out = { textures: {}, uniforms: {}, code: '', map: false, rough: false, alpha: false };
    const add = (tex, colour, name, line) => {
        const t = engineTexture(tex, colour);
        if (!t) return false;
        const x = uvTransform(tex);
        out.textures[name] = t;
        out.uniforms[name + 'A'] = ['vec4f', x.a];
        out.uniforms[name + 'B'] = ['vec2f', x.b];
        out.code += `\t{ let t = textureSample( ${name}, smpAniso4Repeat, vec2f( dot( mat.${name}A.xy, in.uv ), dot( mat.${name}A.zw, in.uv ) ) + mat.${name}B ); ${line} }\n`;
        return true;
    };
    if (m.map) out.map = add(m.map, true, 'sfMap', 's.albedo = s.albedo * t.rgb;');
    if (m.roughnessMap) out.rough = add(m.roughnessMap, false, 'sfRough', 's.roughness = clamp( s.roughness * t.g, 0.03, 1.0 );');
    if (m.alphaMap) out.alpha = add(m.alphaMap, false, 'sfAlpha', 's.alpha = s.alpha * t.g;');
    return out.code ? out : null;
}
function tidewaterOf(m) {
    let col = m.color ? [m.color.r, m.color.g, m.color.b] : [0.8, 0.8, 0.8];
    const maps = mapsOf(m);
    // a texture that could not be made: its average colour, as before
    const avg = maps && maps.map ? null : averageOf(m.map);
    if (avg) col = col.map((v, k) => v * avg[k] * 1.25);
    let rough = m.roughness ?? 0.8;
    if (m.roughnessMap && !(maps && maps.rough)) rough = Math.min(1, rough * 0.6);
    const metal = m.metalness ?? 0;
    // what the maps add to the engine's material
    const textured = (p) => {
        if (!maps) return p;
        p.textures = maps.textures;
        p.uniforms = maps.uniforms;
        p.surface = maps.code;
        if (maps.alpha) p.alphaTest = 0.5;
        return p;
    };
    const done = (mat) => { if (maps) mat.sfUv = true; return mat; };
    const glassy = (m.transmission || 0) > 0.3 || (m.transparent && m.opacity < 0.95);
    if (glassy) {
        // glass: the tint of its body colour, see-through, reflecting the sky; frosted glass less clear
        const tint = m.attenuationColor && (m.transmission || 0) > 0.3 ? [m.attenuationColor.r, m.attenuationColor.g, m.attenuationColor.b] : col;
        const base = [0.55 + 0.35 * tint[0], 0.6 + 0.35 * tint[1], 0.62 + 0.35 * tint[2]].map((v) => Math.min(1, v));
        const opacity = m.transmission > 0.3 ? Math.min(0.85, 0.2 + 0.9 * rough + (1 - m.transmission) * 0.6) : m.opacity;
        const g = physical(textured({ color: base, roughness: Math.max(0.02, rough * 0.6), metalness: Math.min(0.5, metal), transparent: true, opacity,
                             ior: m.ior || 1.5, clearcoat: 1, clearcoatRoughness: 0.02, specularIntensity: 1, side: 'double', depthWrite: false }));
        g.isGlass = true;
        return done(g);
    }
    const p = textured({ color: col, roughness: Math.max(0.03, rough), metalness: metal, side: 'double' });
    if (m.emissive && m.emissive.getHex() !== 0) { p.emissive = [m.emissive.r, m.emissive.g, m.emissive.b]; p.emissiveIntensity = m.emissiveIntensity ?? 1; }
    if (m.clearcoat) return done(physical(Object.assign(p, { clearcoat: m.clearcoat, clearcoatRoughness: m.clearcoatRoughness ?? 0.1 })));
    return done(standard(p));
}
// A mesh whose material draws a texture needs coordinates: metres along its surface (surface_uv.js: floors by plan,
// walls unrolled), as the ordinary page gives them. Vertices are doubled where two faces want different ones, so the
// geometry is made again; nothing is done for a mesh that has them.
function ensureUv(mesh) {
    const g = mesh.geometry;
    if (!mesh.material || !mesh.material.sfUv || g.attributes.uv || !g.index || !g.attributes.normal) return;
    const q = surfaceUv(g.attributes.position.array, g.attributes.normal.array, g.index.array);
    const geo = new BufferGeometry();
    geo.setAttribute('position', new Float32BufferAttribute(q.position, 3));
    geo.setAttribute('normal', new Float32BufferAttribute(q.normal, 3));
    geo.setAttribute('uv', new Float32BufferAttribute(q.uv, 2));
    geo.setIndex(new Uint32BufferAttribute(Uint32Array.from(q.index), 1));
    mesh.geometry = geo;
    g.dispose();
}
// A material for a part: the library's, else its colour (no colour of its own: Sophicfire's default black layer is
// drawn light concrete).
// how many materials and objects the page has made (the status shows them: a count that keeps growing is a leak)
const made = { materials: 0, objects: 0 };
function materialFor(gm, extras, pane) {
    made.materials++;
    const info = infoOf(gm, extras, pane);
    const lib = libraryMaterial(info);
    let mat, name;
    let guess = null, source = 'colour', why = '';
    if (lib) { mat = tidewaterOf(lib.m); name = lib.name; guess = lib.guess || null; source = lib.why === 'panel' ? 'panel' : 'automatic'; why = lib.why === 'panel' ? '' : lib.why; }
    else {
        const c = info.color;
        if (0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2] < 0.03) { mat = tidewaterOf(preset('concrete')); name = 'concrete (no colour)'; }
        else { mat = standard({ color: c, roughness: Math.min(0.95, info.roughness), metalness: info.metallic, side: 'double' }); name = 'its colour'; }
    }
    mat.sfName = name;
    mat.sfGuess = guess;   // chosen from what the part is, not from a material's name: what it went by (materials() lists these)
    mat.sfSource = source;
    mat.sfWhy = why;
    return mat;
}

// The .glb's JSON (parseGLB keeps no node extras: Sophicfire writes each object's layer and name there).
function glbJson(buffer) {
    const dv = new DataView(buffer);
    let o = 12;
    while (o < buffer.byteLength) {
        const len = dv.getUint32(o, true), kind = dv.getUint32(o + 4, true);
        if (kind === 0x4e4f534a) return JSON.parse(new TextDecoder().decode(new Uint8Array(buffer, o + 8, len)));
        o += 8 + len;
    }
    return {};
}

// The meshes of one object's .glb, each primitive placed by its node (metres, y up, at its place).
function meshesOf(buffer) {
    const g = parseGLB(buffer);
    const json = glbJson(buffer);
    const out = [];
    let triangles = 0;
    const visit = (ni, parent, inherited) => {
        const n = g.nodes[ni];
        const extras = Object.assign({}, inherited, (json.nodes && json.nodes[ni] && json.nodes[ni].extras) || {});
        if (n.name && !extras.name) extras.name = n.name;
        const m = new Matrix4();
        if (n.matrix) m.fromArray(n.matrix);
        else m.compose(new Vector3().fromArray(n.t || [0, 0, 0]), new Quaternion().fromArray(n.r || [0, 0, 0, 1]), new Vector3().fromArray(n.s || [1, 1, 1]));
        const world = parent.clone().multiply(m);
        if (n.mesh !== undefined && n.mesh !== null) {
            for (const p of g.meshes[n.mesh]) {
                const P = p.attributes.POSITION;
                if (!P || p.mode !== 4) continue;
                const all = p.indices ? Uint32Array.from(p.indices) : Uint32Array.from({ length: P.array.length / 3 }, (_, i) => i);
                const gm = g.materials ? g.materials[p.material] : null;
                // a window's or a curtain wall's glass is told from its frame (as the ordinary page does)
                const kind = extras.arch_kind || '';
                const split = kind === 'window' || kind === 'curtain_wall' || kind === 'door' ? splitPanes(P.array, all) : null;
                const pieces = split ? [[split[0], true], [split[1], false]] : [[all, false]];
                for (const [idx, pane] of pieces) {
                    if (!idx || !idx.length) continue;
                    const geo = new BufferGeometry();
                    geo.setAttribute('position', new Float32BufferAttribute(Float32Array.from(P.array), 3));
                    if (p.attributes.NORMAL) geo.setAttribute('normal', new Float32BufferAttribute(Float32Array.from(p.attributes.NORMAL.array), 3));
                    geo.setIndex(new Uint32BufferAttribute(Uint32Array.from(idx), 1));
                    geo.applyMatrix4(world);
                    if (!p.attributes.NORMAL) geo.computeVertexNormals();
                    const mat = materialFor(gm, extras, pane);
                    const mesh = new Mesh(geo, mat);
                    ensureUv(mesh);
                    mesh.sfLayer = extras.layer || '';
                    mesh.sfName = extras.name || '';
                    mesh.castShadow = !mat.isGlass;
                    mesh.receiveShadow = true;
                    if (mat.isGlass) mesh.layers.set(LAYERS.TRANSPARENT);
                    out.push(mesh);
                    triangles += idx.length / 3;
                }
            }
        }
        for (const c of n.children || []) visit(c, world, extras);
    };
    for (const r of g.roots) visit(r, new Matrix4(), {});
    return { meshes: out, triangles };
}

// The objects Sophicfire shows now (/live/state.json), each read again when its version changed.
// One at a time: a change while one is being read is read after it.
let syncing = Promise.resolve();
function syncLive() {
    syncing = syncing.catch(() => {}).then(readLive);
    return syncing;
}
async function readLive() {
    const r = await fetch(`/live/state.json?s=${Date.now()}`);
    if (!r.ok) return;
    const state = await r.json();
    const t0 = performance.now();
    const wanted = new Map(state.objects.map((o) => [o.id, o]));
    let removed = 0;
    const moved = new Box3(), boxes = (id) => { const b = new Box3(); const p = parts.get(id); if (p) for (const m of p.meshes) { if (!m.geometry.boundingBox) m.geometry.computeBoundingBox(); b.union(m.geometry.boundingBox); } return b; };
    for (const id of [...parts.keys()]) if (!wanted.has(id)) { moved.union(boxes(id)); dropObject(id); parts.delete(id); removed++; }
    const todo = state.objects.filter((o) => { const had = parts.get(o.id); return !had || had.version !== o.version || had.file !== o.file; });
    loading = { total: todo.length, done: 0 };
    for (const o of todo) {
        made.objects++;
        let got = null;
        try {
            const resp = await fetch(`/live/${o.file}?v=${o.version}`);
            if (resp.ok) got = meshesOf(await resp.arrayBuffer());
        } catch (e) { note('warning', `object ${o.id}: ${e.message}`); }
        ++loading.done;
        if (!got) continue;   // as it was, and asked for again at the next change
        const had = boxes(o.id);
        dropObject(o.id);
        parts.set(o.id, { version: o.version, file: o.file, name: o.name, meshes: got.meshes, triangles: got.triangles });
        // (dragged with the Building tool: where it stands now is its own place again)
        const has = boxes(o.id);
        if (!has.equals(had)) moved.union(had).union(has);
    }
    loading = null;
    builtRects = null;
    for (const [id, p] of parts) { const o = wanted.get(id); p.group = (o && o.group) || 0; p.groupName = (o && o.groupName) || ''; }
    modelBox = new Box3();
    for (const p of parts.values()) for (const m of p.meshes) { if (!m.geometry.boundingBox) m.geometry.computeBoundingBox(); modelBox.union(m.geometry.boundingBox); }
    if (modelBox.isEmpty()) modelBox = null;
    if (hiddenLayers.size) applyHidden();
    else drawModel();
    placeModel();
    if (built && !moved.isEmpty()) replantRound(moved);
    // Sophicfire waits for this before it goes on with a picture, a status ...
    post({ type: 'loaded', objects: parts.size, triangles: [...parts.values()].reduce((a, p) => a + p.triangles, 0), ms: Math.round(performance.now() - t0), changed: todo.length, removed });
}

// The meshes that show now, drawn (each part's own meshes are not in the scene themselves).
function drawModel() {
    if (!batches) return;
    const show = [];
    for (const p of parts.values()) for (const m of p.meshes) if (m.visible) show.push(m);
    // the house being dragged: its meshes go out of the set as their objects come again where they were put
    if (house.lifted) {
        const now = new Set(show);
        for (const m of house.lifted) if (!now.has(m)) house.lifted.delete(m);
        if (!house.lifted.size) house.lifted = null;
    }
    if (!house.lifted) { batches.lift.position.set(0, 0, 0); batches.lift.rotation.y = 0; batches.lift.updateMatrixWorld(true); }
    batches.update(show, house.lifted);
}

// ---------------------------------------------------------------- one building moved by itself
// A building grouped in Sophicfire (Group) is dragged by itself with the Site tools' Building tool: shown at once here,
// and on letting go Sophicfire moves its objects (one undo step; the plants follow when the objects come again).
const house = { lifted: null, timer: null };
// the group of an object when it is a part of the model only (a group of everything is the whole model: 0)
function houseOf(id) {
    const g = id != null && parts.get(id) ? parts.get(id).group : 0;
    if (!g) return null;
    const ids = [], box = new Box3();
    let others = false;
    for (const [k, p] of parts) {
        const shown = p.meshes.filter((m) => m.visible);
        if (p.group !== g) { others = others || shown.length > 0; continue; }
        if (!shown.length) continue;
        ids.push(k);
        for (const m of shown) box.union(m.geometry.boundingBox);
    }
    return others && ids.length ? { group: g, name: parts.get(id).groupName, ids, box } : null;
}
// where the group is put: moved by `by` (metres on the site) and turned by `turn` degrees about its own middle
function houseMatrix(h, by, turn) {
    const a = turn * Math.PI / 180, c = h.box.getCenter(new Vector3());
    const v = new Vector3(by.x, by.y, by.z).applyAxisAngle(new Vector3(0, 1, 0), -(app.turn + (app.placeTurn || 0)));
    const p = c.clone().add(v).sub(c.clone().applyAxisAngle(new Vector3(0, 1, 0), a));
    const m = new Matrix4().makeRotationY(a);
    m.elements[12] = p.x; m.elements[13] = p.y; m.elements[14] = p.z;
    return { p, a, m: Array.from(m.elements) };
}
function houseShow(d) {
    const { p, a } = houseMatrix(d.house, d.by, d.turn);
    batches.lift.position.copy(p);
    batches.lift.rotation.y = a;
    batches.lift.updateMatrixWorld(true);
}
function houseLift(h) {
    house.lifted = new Set();
    for (const id of h.ids) for (const m of parts.get(id).meshes) if (m.visible) house.lifted.add(m);
    drawModel();
}
function houseDown() { clearTimeout(house.timer); house.lifted = null; drawModel(); }
function housePost(ids, matrix, name) {
    post({ type: 'move_objects', ids, matrix, name });
    clearTimeout(house.timer);
    house.timer = setTimeout(() => { if (house.lifted) houseDown(); }, 20000);   // no answer: shown where it is
}
// Sophicfire's answer: the ones that moved wait for their objects; the others are shown where they stayed
function houseMoved(r) {
    const moved = new Set(r.moved || []);
    if (r.why) { say(r.why); setTimeout(() => say(''), 5000); }
    if (!moved.size) site.undo = site.undo.filter((u) => u !== house.entry);
    house.entry = null;
    if (house.lifted) {
        for (const [id, p] of parts) if (!moved.has(id)) for (const m of p.meshes) house.lifted.delete(m);
        if (!house.lifted.size) house.lifted = null;
        drawModel();
    }
    siteSync();
    return true;
}
// the group's outline on the ground, its corners (metres on the site)
function houseCorners(h, d) {
    const b = h.box, e = d ? houseMatrix(h, d.by, d.turn) : null, y = new Vector3(0, 1, 0);
    return [[b.min.x, b.min.z], [b.max.x, b.min.z], [b.max.x, b.max.z], [b.min.x, b.max.z]].map(([x, z]) => {
        const v = new Vector3(x, b.min.y, z);
        if (e) v.applyAxisAngle(y, e.a).add(e.p);
        return toSite([v.x, v.y, v.z]);
    });
}
// the group under the mouse (the model nearer than the ground there), and the point picked
function houseAt(e) {
    const { o, d } = rayOf(e), t = pickModel(o, d), id = pickedId;
    if (!Number.isFinite(t)) return null;
    const g = groundHit(e);
    if (g && g.distanceTo(o) < t - 0.05) return null;
    const h = houseOf(id);
    return h ? { h, y: o.y + d.y * t } : null;
}
// the mouse's point at a height (the one the building was taken at: it stays under the mouse)
function levelHit(e, y) {
    const { o, d } = rayOf(e);
    const t = Math.abs(d.y) > 0.02 ? (y - o.y) / d.y : -1;
    return t > 0 && t < 3000 ? o.clone().addScaledVector(d, t) : null;
}

// Objects of the model came, went or moved (a building moved by itself in Sophicfire): the plants of the ground it left
// and the ground it stands on now placed again.
function replantRound(box) {
    if (!app || !app.vegetation || !panelEnv) return;
    const b = new Box3();
    for (const x of [box.min.x, box.max.x]) for (const z of [box.min.z, box.max.z]) { const p = toSite([x, 0, z]); b.expandByPoint(new Vector3(p[0], 0, p[2])); }
    const env = merge(panelEnv);
    app.siteChanged(null, env.vegetation.plants, footprintsOn(env), { ground: false, plantBox: { x0: b.min.x - 12, z0: b.min.z - 12, x1: b.max.x + 12, z1: b.max.z + 12 } });
}

function dropObject(id) {
    const p = parts.get(id);
    if (!p) return;
    for (const m of p.meshes) { if (m.geometry.dispose) m.geometry.dispose(); if (m.material && m.material.dispose) m.material.dispose(); }
}

// The model's centre on the pad, its foot at the pad's height; the camera moves with it.
// The model is put on the pad once (its middle on the pad's middle, its foot at the pad's height); after that it
// moves on the site as it moves in Sophicfire (lowered, it sinks into the ground; moved, it leaves the middle).
// terrain.modelSea (metres, the model's own height of its sea level) puts that height on the real sea instead: a
// model that brings its own beach and waterline meets the water there.
let anchored = null;
// The box of the model the site was made for (its middle on the pad's middle, the pad's and the beach's size):
// terrain.fitted [x0, y0, z0, x1, y1, z1] (metres, the page's frame), written into the scene when first built. The
// model's box as it is now would shift the whole site when the file is opened again after one building was moved.
function fittedBox(t) {
    const f = t && t.fitted;
    return Array.isArray(f) && f.length === 6 && f.every(Number.isFinite) ? new Box3(new Vector3(f[0], f[1], f[2]), new Vector3(f[3], f[4], f[5])) : modelBox;
}
// given to a scene that has none (or one of another model, standing apart from this one): true when it has to be written
function fitSite(env) {
    if (!modelBox) return false;
    if (Array.isArray(env.terrain.fitted) && fittedBox(env.terrain).intersectsBox(modelBox)) return false;
    env.terrain.fitted = [...modelBox.min.toArray(), ...modelBox.max.toArray()].map((v) => Math.round(v * 1000) / 1000);
    return true;
}
// only those numbers put into the scene's code (the rest of it stays as it was written)
async function writeFitted(fitted) {
    try {
        const r = await fetch(`/scene/current.js?e=${Date.now()}`);
        if (!r.ok) return;
        const code = await r.text(), at = code.search(/export\s+const\s+environment\s*=/);
        if (at < 0) return;
        const text = `fitted: ${JSON.stringify(fitted)}`;
        const rest = code.slice(at);
        const out = /\bfitted\s*:\s*\[[^\]]*\]/.test(rest) ? rest.replace(/\bfitted\s*:\s*\[[^\]]*\]/, text)
            : rest.replace(/\bterrain\s*:\s*\{/, (m) => `${m} ${text},`);
        if (out !== rest) post({ type: 'environment_edit', code: code.slice(0, at) + out });
    } catch (e) { note('warning', `the site's size: ${e.message}`); }
}
let shoreGiven = false;
function placeModel() {
    if (!app) return;
    const ground = app.env.terrain.ground;
    const sea = Number.isFinite(app.env.terrain.modelSea) ? app.env.terrain.modelSea : null;
    const key = JSON.stringify([ground, sea]);
    if (anchored !== key) {
        if (modelBox) {
            const b = fittedBox(app.env.terrain), c = b.getCenter(new Vector3());
            offset.set(-c.x, sea !== null ? -sea : ground - b.min.y, -c.z);
            anchored = key;
        } else offset.set(0, ground, 0);
    }
    app.model.position.copy(offset);
    app.model.updateMatrixWorld(true);
    // the viewport's camera again only while following it: a view of one's own stays where it is (the model coming
    // again after a Site edit used to put the view back where Sophicfire's was)
    if (lastCamera && follow) applyCamera(lastCamera);
}

// A point of Sophicfire's model (the page's frame) where it is in the environment: moved onto the pad, then turned.
// (then put where the Site tools placed it: terrain.place)
function toSite(p) {
    const v = new Vector3(p[0] + offset.x, p[1] + offset.y, p[2] + offset.z);
    if (app) {
        v.applyAxisAngle(new Vector3(0, 1, 0), app.turn + (app.placeTurn || 0));
        v.add(app.modelTurn.position);
    }
    return [v.x, v.y, v.z];
}
function fromSite(v) {
    const w = v.clone();
    if (app) {
        w.sub(app.modelTurn.position);
        w.applyAxisAngle(new Vector3(0, 1, 0), -(app.turn + (app.placeTurn || 0)));
    }
    return [w.x - offset.x, w.y - offset.y, w.z - offset.z];
}

function applyCamera(c) {
    orbit.target = null;
    let eye = toSite(c.eye);
    const target = toSite(c.target);
    // never below the ground or the water: lifted to 1.6 m over what is under it
    if (app) {
        const floor = Math.max(app.terrainData.heightAt(eye[0], eye[2]), 0) + 1.6;
        if (eye[1] < floor) eye = [eye[0], floor, eye[2]];
    }
    app.setView({ eye, target, fov: c.fov });
}

// ---------------------------------------------------------------- the scene

async function importScene(version) {
    return await new Promise((resolve, reject) => {
        const key = `__sfScene${version}`;
        const el = document.createElement('script');
        el.type = 'module';
        el.textContent = `import * as m from '/scene/current.js?v=${version}'; window['${key}'](m);`;
        const gone = () => reject(new Error('the scene did not load (a syntax error, or an import that was not found)'));
        const timer = setTimeout(gone, 30000);   // a slow machine took more than 8 s
        el.addEventListener('error', () => { clearTimeout(timer); setTimeout(gone, 50); });   // an import not found (a syntax error's own line comes first)
        const once = (ev) => {
            if (!String(ev.filename || '').includes('/scene/') && !/module (specifier|name)/i.test(ev.message || '')) return;   // (a library's name not known is told of the page)
            clearTimeout(timer); window.removeEventListener('error', once);
            reject(Object.assign(new Error(ev.message), { line: ev.lineno, column: ev.colno }));
        };
        window[key] = (m) => { clearTimeout(timer); window.removeEventListener('error', once); delete window[key]; resolve(m); };
        window.addEventListener('error', once);
        document.head.appendChild(el);
        setTimeout(() => el.remove(), 0);
    });
}

function footprintsOn(env) {
    if (!modelBox) return [];
    const box = fittedBox(env.terrain), c = box.getCenter(new Vector3()), size = box.getSize(new Vector3());
    const facing = Number(env.terrain.seaFacing ?? 180);
    const place = env.terrain.place || {};
    const turn = ((((facing - 180) % 360 + 540) % 360 - 180) + (Number(place.turn) || 0)) * Math.PI / 180;
    const long = size.x >= size.z, L = long ? size.x : size.z, W = long ? size.z : size.x;
    const n = Math.max(1, Math.ceil(L / Math.max(W, 4)));
    const out = [];
    for (let i = 0; i < n; i++) {
        const t = (i + 0.5) / n - 0.5;
        const v = new Vector3(long ? t * L : 0, 0, long ? 0 : t * L).applyAxisAngle(new Vector3(0, 1, 0), turn);
        out.push({ x: v.x + (Number(place.x) || 0), z: v.z + (Number(place.z) || 0), r: Math.hypot(W, L / n) / 2 + 3 });
    }
    out.builtDist = builtDist(c, turn, place);
    return out;
}
// How far (metres) a point of the site is from the nearest of the model's objects, seen from above (negative within
// its box): the plants keep clear of every building where it stands now.
let builtRects = null;
function rectsNow() {
    if (builtRects) return builtRects;
    const all = [];
    for (const p of parts.values()) for (const m of p.meshes) { const b = m.geometry.boundingBox; if (b && b.max.y - b.min.y > 0.02) all.push([b.min.x, b.min.z, b.max.x, b.max.z]); }
    all.sort((a, b) => (b[2] - b[0]) * (b[3] - b[1]) - (a[2] - a[0]) * (a[3] - a[1]));
    const keep = [];   // (one inside another adds nothing)
    for (const r of all) if (!keep.some((k) => r[0] >= k[0] && r[1] >= k[1] && r[2] <= k[2] && r[3] <= k[3])) keep.push(r);
    return (builtRects = keep);
}
function builtDist(c, turn, place) {
    const rects = rectsNow(), cos = Math.cos(turn), sin = Math.sin(turn), px = Number(place.x) || 0, pz = Number(place.z) || 0;
    const a = [Infinity, Infinity, -Infinity, -Infinity];
    for (const r of rects) { a[0] = Math.min(a[0], r[0]); a[1] = Math.min(a[1], r[1]); a[2] = Math.max(a[2], r[2]); a[3] = Math.max(a[3], r[3]); }
    return (x, z) => {
        const u = x - px, v = z - pz;
        const mx = u * cos - v * sin + c.x, mz = u * sin + v * cos + c.z;
        if (mx < a[0] - 25 || mx > a[2] + 25 || mz < a[1] - 25 || mz > a[3] + 25) return 1e9;
        let d = 1e9;
        for (const r of rects) {
            const dx = Math.max(r[0] - mx, mx - r[2]), dz = Math.max(r[1] - mz, mz - r[3]);
            d = Math.min(d, dx > 0 && dz > 0 ? Math.hypot(dx, dz) : Math.max(dx, dz));
        }
        return d;
    };
}

// the site as built: the pad wide enough for the model with room around it; a coast keeps the water off the pad,
// unless the scene says how far it is (the pad then stops at the beach). A copy: the scene's own numbers stay as written.
function sizedTerrain(t) {
    const out = Object.assign({}, t);
    if (modelBox) {
        const s = fittedBox(t).getSize(new Vector3());
        out.pad = Math.max(Number(out.pad) || 0, Math.hypot(s.x, s.z) / 2 + 15);
        if (out.type === 'coast' && !shoreGiven) out.shore = Math.max(out.shore, out.pad + out.beach + 10);
    }
    return out;
}
// the hand edits of the Site tools as applied now
const editsOf = (env) => JSON.stringify({ place: env.terrain.place || null, shoreline: env.terrain.shoreline || [], shape: env.terrain.shape || [], cover: env.terrain.cover || [], padCover: env.terrain.padCover || 'grass', plants: env.vegetation.plants || [] });
let appliedEdits = '';
// the site's edits applied in place (no building again): the pad, the waterline and the ground made again when they
// changed, the plants scattered again, the building moved
function applyEdits(env) {
    const now = JSON.parse(editsOf(env)), was = appliedEdits ? JSON.parse(appliedEdits) : null;
    appliedEdits = editsOf(env);
    app.setPlace(env.terrain.place);
    if (lastCamera && follow) applyCamera(lastCamera);
    if (!was) return null;
    const p0 = was.place || {}, p1 = now.place || {};
    const moved = (Number(p0.x) || 0) !== (Number(p1.x) || 0) || (Number(p0.z) || 0) !== (Number(p1.z) || 0);
    const shoreMoved = JSON.stringify(was.shoreline) !== JSON.stringify(now.shoreline);
    const padChanged = was.padCover !== now.padCover;
    const covered = JSON.stringify(was.cover) !== JSON.stringify(now.cover) || padChanged;
    const shaped = JSON.stringify(was.shape) !== JSON.stringify(now.shape) || covered;
    const ground = moved || shoreMoved || shaped;
    const plants = ground || (Number(p0.turn) || 0) !== (Number(p1.turn) || 0) || JSON.stringify(was.plants) !== JSON.stringify(now.plants);
    if (!ground && !plants) return null;
    // the box of the site that changed (metres): the pad where it was and where it is, the strokes added or taken
    // away, the stretch of shore the points move (with the seabed in front of it)
    const td = app.terrainData, sized = sizedTerrain(env.terrain);
    let box = null;
    const add = (x0, z0, x1, z1) => { box = box ? [Math.min(box[0], x0), Math.min(box[1], z0), Math.max(box[2], x1), Math.max(box[3], z1)] : [x0, z0, x1, z1]; };
    if (moved) {
        const R = Number(sized.pad) + 30;
        for (const p of [p0, p1]) add((Number(p.x) || 0) - R, (Number(p.z) || 0) - R, (Number(p.x) || 0) + R, (Number(p.z) || 0) + R);
    }
    if (shaped) {
        const diff = (A, B, at) => {
            const a = new Set(A.map((d) => JSON.stringify(d))), b = new Set(B.map((d) => JSON.stringify(d)));
            for (const d of [...A.filter((x) => !b.has(JSON.stringify(x))), ...B.filter((x) => !a.has(JSON.stringify(x)))]) { const [x, z, r] = at(d); add(x - r, z - r, x + r, z + r); }
        };
        diff(was.shape, now.shape, (d) => [d[0], d[1], d[2]]);
        diff(was.cover, now.cover, (d) => [d[1], d[2], d[3]]);
        if (padChanged) { const R = Number(sized.pad) + 30; add((Number(p1.x) || 0) - R, (Number(p1.z) || 0) - R, (Number(p1.x) || 0) + R, (Number(p1.z) || 0) + R); }
        // a stroke taken away from the middle: the ones after it change too (they are applied in order); the box holds
        if (!box) add(0, 0, 0, 0);
    }
    if (shoreMoved) {
        if (td.site.type === 'coast') {
            const xs = [...was.shoreline, ...now.shoreline].map((q) => q[0]);
            const span = Math.max(...xs) - Math.min(...xs);
            const ease = Math.max(60, span * 0.5) + 200;
            add(Math.min(...xs) - ease, -1100, Math.max(...xs) + ease, 1100);
        } else add(-1100, -1100, 1100, 1100);
    }
    const region = box ? td.texels(box[0], box[1], box[2], box[3]) : null;
    // where the plants may change: that box, the plants painted or taken away, and round the building where it was
    // and is (the plants near it follow it)
    let pbox = box ? box.slice() : null, pall = !!(box && shoreMoved && td.site.type !== 'coast');
    const padd = (x0, z0, x1, z1) => { pbox = pbox ? [Math.min(pbox[0], x0), Math.min(pbox[1], z0), Math.max(pbox[2], x1), Math.max(pbox[3], z1)] : [x0, z0, x1, z1]; };
    {
        const a = new Set(was.plants.map((d) => JSON.stringify(d))), b = new Set(now.plants.map((d) => JSON.stringify(d)));
        for (const d of [...was.plants.filter((x) => !b.has(JSON.stringify(x))), ...now.plants.filter((x) => !a.has(JSON.stringify(x)))]) { const x = Number(d[1]), z = Number(d[2]), r = Number(d[3]); padd(x - r, z - r, x + r, z + r); }
    }
    if (moved || (Number(p0.turn) || 0) !== (Number(p1.turn) || 0)) for (const p of [p0, p1]) padd((Number(p.x) || 0) - 150, (Number(p.z) || 0) - 150, (Number(p.x) || 0) + 150, (Number(p.z) || 0) + 150);
    const plantBox = pbox && !pall ? { x0: pbox[0] - 8, z0: pbox[1] - 8, x1: pbox[2] + 8, z1: pbox[3] + 8 } : null;
    // the shore field and the breaking waves again when the water's edge may have moved
    let nearWater = shoreMoved;
    if (!nearWater && region) {
        for (let j = region.j0; j <= region.j1 && !nearWater; j += 4) for (let i = region.i0; i <= region.i1; i += 4) if (td.heights[j * td.res + i] < 1.5) { nearWater = true; break; }
    }
    const ms = app.siteChanged(sized, now.plants, footprintsOn(env), { region, ground, shore: nearWater, breakers: shoreMoved, plants, plantBox });
    if (region && ground) {
        for (let j = region.j0; j <= region.j1 && !nearWater; j += 4) for (let i = region.i0; i <= region.i1; i += 4) if (td.heights[j * td.res + i] < 1.5) { nearWater = true; break; }
        if (nearWater && !ms.shore && td.hasSea) Object.assign(ms, app.siteChanged(sized, now.plants, footprintsOn(env), { region: { i0: 0, j0: 0, i1: -1, j1: -1 }, ground: false, shore: true, plants: false }));
    }
    return ms;
}

async function build(env) {
    say('Building the environment…');
    const refit = fitSite(env);
    // the building's footprint on the site (circles along its box, turned with it): the plants keep clear of it
    env.vegetation.footprints = footprintsOn(env);
    app = new EnvApp(Object.assign({}, env, { terrain: sizedTerrain(env.terrain) }));
    appliedEdits = editsOf(env);
    window.__env = app;
    const t0 = performance.now();
    await app.init((p, text) => say(text));
    const i = GPU.adapter?.info || {}, lim = GPU.adapter?.limits || {};
    note('info', `WebGPU (${(/(Edg|Chrome|Version)\/[\d.]+/g.exec(navigator.userAgent.replace(/Chrome\/[\d.]+(?=.*Edg)/, '')) || [''])[0]}): ${[i.vendor, i.architecture, i.device, i.description].filter(Boolean).join(' ')}; textures a stage ${lim.maxSampledTexturesPerShaderStage}, storage textures ${lim.maxStorageTexturesPerShaderStage}, uniform buffers ${lim.maxUniformBuffersPerShaderStage}`);
    batches = app.modelBatches = new Batches(app.model);
    drawModel();
    placeModel();
    app.beforeFrame = (dt) => { playStep(dt); showStep(dt); siteDraw(); };
    app.onFrame = finishTextures;   // (after the frame has begun: the smaller levels are drawn with the frame's own commands)
    app.onPlanting = () => say('Planting…');
    app.onPlanted = (ms) => { say(''); note('info', `the site changed in place: ${JSON.stringify(ms)}`); };
    siteResume();
    panelFrom(env);
    app.start();
    built = true;
    say('');
    if (refit) writeFitted(env.terrain.fitted);
    app.buildSeconds = (performance.now() - t0) / 1000;
    if (measureWanted) setTimeout(measureNow, 3000);
}

// a scene's `export const measure` (env/Measure.js): where the frame time goes, from its views, once built
let measureWanted = null, measured = null, measureKey = '';
async function measureNow() {
    if (measured && measured.running) { setTimeout(measureNow, 1000); return; }   // one at a time
    const m = measureWanted;
    measureWanted = null;
    if (!m || !app) return;
    measured = { running: true };
    const best = app.settings.renderScale, autoWas = app._auto ? app._auto.scale : null;
    try {
        const at = app.modelTurn.position;
        // auto: seconds of the ordinary loop with the automatic scale, its frame rate and scale each second
        if (m.auto) {
            const views = m.views && m.views.length ? m.views : [null];
            const out = { auto: [] };
            if (m.start && app._auto) { app._auto.scale = m.start; app._applyScale(m.start); }
            for (const v of views) {
                if (v) app.setView({ eye: v.eye.map((x, k) => x + at.getComponent(k)), target: v.target.map((x, k) => x + at.getComponent(k)), fov: v.fov || 50 });
                for (let i = 0; i < m.auto; i++) {
                    await new Promise((r) => setTimeout(r, 1000));
                    out.auto.push([v ? v.name : '', i, Math.round(app.fps), app.scaleNow]);
                }
            }
            measured = out;
            note('info', `measured: ${JSON.stringify(measured).slice(0, 4000)}`);
            return;
        }
        if (m.scale) app.setRenderScale(m.scale);
        app.holdBestScale(true);
        measured = await measureFrames(app, {
            setView: (v) => app.setView({ eye: v.eye.map((x, k) => x + at.getComponent(k)), target: v.target.map((x, k) => x + at.getComponent(k)), fov: v.fov || 50 }),
            setSize: (w, h) => setOutputSize(w, h),
            endSize: () => app.engine.resize(),
        }, m);
        measured.scale = app.scaleNow;
        note('info', `measured: ${JSON.stringify(measured).slice(0, 4000)}`);
    } catch (e) { measured = { error: errText(e) }; note('error', errText(e)); }
    finally {
        app.setRenderScale(best);
        if (autoWas !== null && !m.auto) app._auto.scale = Math.min(autoWas, best);
        app.holdBestScale(false);
    }
}

// What needs the environment built again (the rest changes in place: applyLive).
// (the Site tools' edits change in place: applyEdits)
function buildKey(env) {
    const terrain = Object.assign({}, env.terrain);
    for (const k of ['place', 'shoreline', 'shape', 'cover', 'padCover', 'fitted']) delete terrain[k];
    return JSON.stringify({ terrain, atmosphere: env.atmosphere, density: env.vegetation.density, climate: env.vegetation.climate === 'temperate',
                            plants: env.vegetation.on !== false && !(app && app.vegetation) && built });
}

const noGpu = 'An environment scene needs WebGPU: ' + (window.chrome && window.chrome.webview
    ? 'a graphics card with Direct3D 12 and its current driver, and an up-to-date Windows (its Microsoft Edge WebView2 Runtime). The other scenes work without it.'
    : 'macOS 26 or newer. The other scenes work without it.');
async function loadScene(version) {
    sceneError = null;
    try {
        const mod = await importScene(version);
        const wants = String(mod.renderer || 'webgl').toLowerCase();
        if (wants !== 'environment') {
            post({ type: 'renderer', want: wants === 'webgpu' ? 'webgpu' : 'webgl', version });
            return { ok: true, reloading: wants === 'webgpu' ? 'webgpu' : 'webgl' };
        }
        const env = merge(mod.environment || {});
        shoreGiven = mod.environment?.terrain?.shore != null;
        if (built && !env.terrain.fitted && panelEnv && panelEnv.terrain.fitted) env.terrain.fitted = panelEnv.terrain.fitted;
        const key = buildKey(env);
        if (built && key !== envKey) {
            // another site, other plants or clouds: the page comes up again and builds it (the camera and the Site
            // tools as they were)
            siteKeep();
            location.reload();
            return { ok: true, rebuilding: true };
        }
        // the same site: the time of day, the weather, the sea and the plants change in place
        if (built) {
            app.applyLive(env);
            if (editsOf(env) !== appliedEdits) applyEdits(env);
            panelFrom(env);
        }
        sceneName = mod.name || '';
        // once for each measure: the window loads a scene more than once
        if (mod.measure && typeof mod.measure === 'object' && measureKey !== JSON.stringify(mod.measure)) { measureKey = JSON.stringify(mod.measure); measureWanted = mod.measure; if (built) setTimeout(measureNow, 1000); }
        if (typeof mod.duration === 'number') duration = mod.duration;
        if (!building) {
            envKey = key;
            // marked as building before waiting for the model: a second call meanwhile (the page coming up and the
            // window asking for its scene) built a second environment, whose shaders then met the first one's
            building = (async () => {
                if (!modelBox) await syncLive().catch(() => {});
                await build(env);
            })().catch((e) => {
                note('error', errText(e));
                const text = /WebGPU is not available|No WebGPU adapter/.test(e.message) ? noGpu : 'The environment could not be built: ' + e.message;
                sceneError = { text };
                if (!built) app = window.__env = null;   // half made: nothing may ask it for its state
                say('');
                failed.textContent = text;
                failed.style.display = 'flex';
                post({ type: 'scene', ok: false, error: sceneError, errors: 0, version });
            });
        }
    } catch (e) {
        sceneError = { text: e.message, line: e.line || 0, column: e.column || 0 };
    }
    post({ type: 'scene', ok: !sceneError, error: sceneError, errors: 0, version });
    return { ok: !sceneError, error: sceneError };
}

// ---------------------------------------------------------------- the walk (as in the ordinary page: walk.js)
// The same first-person walker, on the site: the terrain is its ground (no deeper than a little under the sea's
// surface: one wades, not dives), the building's triangles its floors and walls. W A S D or the arrows, the mouse to
// look, Space to jump, Shift to run, Esc to leave.
let play = null;   // { mode: 'walk', elapsed, walker, fov }
const WALK_FOV = 45;   // degrees, vertical: about a 29 mm lens (62 looked down at one's feet in a wide window)
const keysDown = new Set();
const WALK_KEYS = { forward: ['KeyW', 'ArrowUp'], back: ['KeyS', 'ArrowDown'], left: ['KeyA', 'ArrowLeft'], right: ['KeyD', 'ArrowRight'],
                    run: ['ShiftLeft', 'ShiftRight'], jump: ['Space'] };
const walkInput = () => { const i = {}; for (const k in WALK_KEYS) i[k] = WALK_KEYS[k].some((c) => keysDown.has(c)); return i; };
const proxy = new THREE.PerspectiveCamera();
let helpBox = null;
function showHelp(text) {
    if (!text) { if (helpBox) { helpBox.remove(); helpBox = null; } return; }
    if (!helpBox) {
        helpBox = document.createElement('div');
        helpBox.style.cssText = 'position:fixed;left:12px;bottom:12px;padding:6px 10px;border-radius:6px;background:rgba(20,22,28,0.62);' +
            'color:#f2f2f2;font:13px -apple-system,"PingFang SC",sans-serif;pointer-events:none;z-index:10;max-width:80%';
        document.body.appendChild(helpBox);
    }
    helpBox.textContent = text;
}
function groundAt(x, z) { return Math.max(app.terrainData.heightAt(x, z), app.seaOn ? -1.2 : -1e9); }
function makeWalker() {
    const t0 = performance.now();
    const w = createWalker(THREE, Octree, Capsule, { groundAt });
    w.begin();
    app.modelTurn.updateMatrixWorld(true);
    const m = new THREE.Matrix4().fromArray(app.model.matrixWorld.elements);
    for (const p of parts.values()) for (const mesh of p.meshes) {
        const g = mesh.geometry;
        w.addMesh(g.attributes.position.array, g.index ? g.index.array : null, m, 0.05);
    }
    w.build();
    return { w, ms: Math.round(performance.now() - t0) };
}
function walkerToCamera(dt) {
    play.walker.applyTo(proxy, dt);
    proxy.updateMatrixWorld();
    const d = new THREE.Vector3(0, 0, -1).applyQuaternion(proxy.quaternion);
    const e = proxy.position;
    app.setView({ eye: [e.x, e.y, e.z], target: [e.x + d.x, e.y + d.y, e.z + d.z], fov: WALK_FOV });
}
function startPlay(o) {
    if (play) stopPlay('restart', true);
    const { w, ms } = makeWalker();
    play = { mode: 'walk', elapsed: 0, walker: w, built: ms, fov: app.camera.fov };
    const c = app.camera;
    let eye = c.position.clone();
    if (o.at) eye = new Vector3().fromArray(toSite(o.at));
    if (o.atSite) eye = new Vector3().fromArray(o.atSite);
    const dir = c.getWorldDirection(new Vector3());
    const yaw = o.yaw !== undefined ? (o.yaw * Math.PI) / 180 : Math.atan2(-dir.x, -dir.z);
    // from a view high above the site the walk starts on the ground in front of the building, looking at it
    let at = new THREE.Vector3(eye.x, eye.y, eye.z);
    if (!o.at && !o.atSite && eye.y - groundAt(eye.x, eye.z) > 30) {
        const r = modelBox ? Math.max(12, modelBox.getSize(new Vector3()).length() * 0.6) : 20;
        const h = Math.hypot(dir.x, dir.z) || 1;
        at.set(-dir.x / h * r, 0, -dir.z / h * r);
        at.y = groundAt(at.x, at.z) + 1.6;
    }
    w.placeAt(at, yaw, true);
    walkerToCamera(0);
    showHelp(o.help || 'Walk: W A S D or the arrows to move · drag (or click, then move) the mouse to look · Space to jump · Shift to run · Esc to leave');
    app.engine.canvas.tabIndex = 0;
    app.engine.canvas.focus();
    post({ type: 'play', on: true, mode: 'walk' });
}
function stopPlay(why, quiet) {
    if (!play) return;
    play = null;
    keysDown.clear();
    if (document.pointerLockElement) { try { document.exitPointerLock(); } catch (e) { /* ok */ } }
    showHelp(null);
    if (lastCamera && follow) applyCamera(lastCamera);
    // the mouse turns the camera from where the walk ended, round a point a few metres ahead
    orbit.target = app.camera.position.clone().addScaledVector(app.camera.getWorldDirection(new Vector3()), 8);
    if (!quiet) post({ type: 'play', on: false, mode: 'walk', why });
}
function playStep(dt) {
    if (!play) return;
    play.elapsed += dt;
    play.walker.step(dt, walkInput(), -200);
    walkerToCamera(dt);
}
function playState() {
    const w = play && play.walker;
    const r = (v) => v.toArray().map((x) => Math.round(x * 1000) / 1000);
    return { on: !!play, mode: play ? 'walk' : null, elapsed: play ? Math.round(play.elapsed * 100) / 100 : 0,
             eye: w ? fromSite(w.eye()) : null, feet: w ? fromSite(w.feet()) : null, site: w ? r(w.feet()) : null,
             yaw: w ? Math.round((w.yaw * 180) / Math.PI * 10) / 10 : null, onFloor: w ? w.onFloor : null,
             triangles: w ? w.triangles : 0, octreeMs: play ? play.built : 0, pointerLocked: !!document.pointerLockElement };
}
window.addEventListener('keydown', (e) => {
    if (!play) return;
    if (e.code === 'Escape') { e.preventDefault(); stopPlay('Esc'); return; }
    keysDown.add(e.code);
    if (!e.metaKey) e.preventDefault();
});
window.addEventListener('keyup', (e) => { if (play) keysDown.delete(e.code); });
window.addEventListener('blur', () => keysDown.clear());
let dragLook = null;
function pointerEvent(e) {
    if (!play) return;
    const w = play.walker;
    if (e.type === 'pointerdown') {
        dragLook = { x: e.clientX, y: e.clientY };
        const el = app.engine.canvas;
        if (!document.pointerLockElement && el.requestPointerLock) {
            try { const r = el.requestPointerLock(); if (r && r.catch) r.catch(() => {}); } catch (err) { /* drag instead */ }
        }
    } else if (e.type === 'pointerup') dragLook = null;
    else if (e.type === 'pointermove') {
        if (document.pointerLockElement) w.look(e.movementX * 0.0022, e.movementY * 0.0022);
        else if (dragLook) { w.look((e.clientX - dragLook.x) * 0.004, (e.clientY - dragLook.y) * 0.004); dragLook = { x: e.clientX, y: e.clientY }; }
    }
}
for (const type of ['pointerdown', 'pointermove', 'pointerup']) window.addEventListener(type, pointerEvent);
document.addEventListener('pointerlockchange', () => { if (play) post({ type: 'pointer_lock', on: !!document.pointerLockElement }); });

// ---------------------------------------------------------------- the presentation (as in the ordinary page: show.js)
// Sophicfire sends one stop at a time (sfHost.showGo): the camera glides, cuts or fades to it, the caption comes in,
// something may move while it stays, the sun may go round; then (autoplay) the page asks for the next. The caption and
// the fade are drawn on a 2D layer over the picture and go into pictures and videos.
let show = null;   // { player, stop, fade, captionAlpha, phase, posted, walking, sunPath }
let hiddenLayers = new Set();
const capCanvas = document.createElement('canvas');
Object.assign(capCanvas.style, { position: 'absolute', inset: '0', width: '100%', height: '100%', pointerEvents: 'none', display: 'none' });
document.getElementById('app').appendChild(capCanvas);
let capKey = '';
const SHOW_FONT = '-apple-system, "PingFang SC", "Helvetica Neue", "Microsoft YaHei", sans-serif';
function wrapLines(ctx, text, width) {
    const out = [];
    for (const para of String(text).split('\n')) {
        let line = '';
        const tokens = para.match(/[\u2e80-\u9fff\uf900-\ufaff\uff00-\uffef]|[^\s\u2e80-\u9fff\uf900-\ufaff\uff00-\uffef]+|\s+/g) || [''];
        for (const tk of tokens) {
            const tryLine = line + tk;
            if (ctx.measureText(tryLine).width > width && line.trim()) { out.push(line.trimEnd()); line = tk.trimStart(); } else line = tryLine;
        }
        out.push(line);
    }
    return out;
}
function paintCaption(w, h) {
    const s = show.stop;
    const key = [w, h, s.title, s.caption, s.number, s.total, show.captionAlpha.toFixed(2), show.fade.toFixed(3)].join('|');
    if (key === capKey) return;
    capKey = key;
    const c = capCanvas;
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    const ctx = c.getContext('2d');
    ctx.clearRect(0, 0, w, h);
    ctx.globalAlpha = show.captionAlpha;
    const title = s.title || '', caption = s.caption || '';
    const m = Math.round(h * 0.055), tSize = Math.round(h * 0.046), cSize = Math.round(h * 0.027), nSize = Math.round(h * 0.022);
    ctx.font = `${cSize}px ${SHOW_FONT}`;
    const lines = caption ? wrapLines(ctx, caption, w * 0.6) : [];
    if (title || lines.length) {
        const band = (title ? tSize * 1.5 : 0) + lines.length * cSize * 1.45 + m * 1.6;
        const g = ctx.createLinearGradient(0, h - band * 1.5, 0, h);
        g.addColorStop(0, 'rgba(0,0,0,0)'); g.addColorStop(0.45, 'rgba(0,0,0,0.38)'); g.addColorStop(1, 'rgba(0,0,0,0.62)');
        ctx.fillStyle = g;
        ctx.fillRect(0, h - band * 1.5, w, band * 1.5);
        let y = h - m - lines.length * cSize * 1.45;
        ctx.fillStyle = '#ffffff';
        if (title) { ctx.font = `600 ${tSize}px ${SHOW_FONT}`; ctx.fillText(title, m, y - tSize * 0.35); }
        ctx.font = `${cSize}px ${SHOW_FONT}`;
        ctx.fillStyle = 'rgba(255,255,255,0.88)';
        for (const l of lines) { y += cSize * 1.45; ctx.fillText(l, m, y - cSize * 0.3); }
    }
    if (s.total > 1) {
        ctx.font = `500 ${nSize}px ${SHOW_FONT}`;
        ctx.fillStyle = 'rgba(255,255,255,0.8)';
        ctx.textAlign = 'right';
        ctx.fillText(`${s.number} / ${s.total}`, w - m, h - m);
        ctx.textAlign = 'left';
    }
    ctx.globalAlpha = 1;
    if (show.fade > 0.001) { ctx.fillStyle = `rgba(0,0,0,${show.fade})`; ctx.fillRect(0, 0, w, h); }
}
function turnSun(v) { return new Vector3().fromArray(v).normalize().applyAxisAngle(new Vector3(0, 1, 0), app.turn); }
function siteCamera(c) { return { eye: toSite(c.eye), target: toSite(c.target), fov: c.fov }; }
function showGo(s) {
    if (play) stopPlay('show', true);
    follow = false;
    const cam = app.camera, d = cam.getWorldDirection(new Vector3());
    const from = { eye: cam.position.toArray(), target: cam.position.clone().addScaledVector(d, 20).toArray(), fov: cam.fov };
    const stop = Object.assign({}, s);
    if (s.instant) stop.transition = 'cut';
    stop.camera = s.camera ? siteCamera(s.camera) : from;
    show = { player: createStopPlayer(from, stop), stop, fade: 0, captionAlpha: 0, phase: 'move', posted: false, walking: false,
             sunPath: s.sunPath && s.sunPath.length ? s.sunPath : null };
    app.sunOverride = show.sunPath ? turnSun(show.sunPath[0]) : null;   // none: the environment's own hour again
    app.updateSun();
    capKey = '';
    capCanvas.style.display = '';
    panel.style.display = 'none';
    showHelp(null);
    showStep(s.still ? (stop.transition === 'cut' ? 0 : (stop.glide ?? 2.5)) + 0.6 : 0);
    return showState();
}
function showStep(dt) {
    if (!show || show.walking) return;
    const st = show.player.step(dt);
    app.setView(st.camera);
    show.fade = st.fade;
    show.captionAlpha = st.captionAlpha;
    show.phase = st.phase;
    if (show.sunPath && show.sunPath.length > 1 && st.phase !== 'move') { app.sunOverride = turnSun(sunOn(show.sunPath, st.sunK)); app.updateSun(); }
    paintCaption(app.engine.canvas.width, app.engine.canvas.height);
    if (show.stop.walk && st.phase !== 'move' && !show.walking) {
        show.walking = true;
        const dir = app.camera.getWorldDirection(new Vector3());
        startPlay({ atSite: app.camera.position.toArray(), yaw: (Math.atan2(-dir.x, -dir.z) * 180) / Math.PI,
                    help: 'Walk here: W A S D · the mouse to look · Enter or PageDown: the next stop · Esc: stop walking' });
        return;
    }
    if (st.phase === 'done' && !show.posted) {
        show.posted = true;
        if (show.stop.auto) post({ type: 'show', event: 'next', why: 'time' });
    }
}
function endShow() {
    if (!show) return;
    if (play) stopPlay('show', true);
    show = null;
    capCanvas.style.display = 'none';
    capCanvas.width = 0;
    panel.style.display = '';
    app.sunOverride = null;
    app.updateSun();
    showHelp(null);
}
function showState() {
    if (!show) return { on: false };
    const c = app.camera, d = c.getWorldDirection(new Vector3());
    const r = (a) => a.map((v) => Math.round(v * 1000) / 1000);
    const s = app.atmosphere.sunDir.value.clone().applyAxisAngle(new Vector3(0, 1, 0), -app.turn);   // in the page's frame, as runtime.js
    return { on: true, sun: s.toArray().map((v) => Math.round(v * 10000) / 10000), number: show.stop.number, total: show.stop.total, phase: show.phase || 'move',
             time: Math.round(show.player.time * 100) / 100, length: Math.round(show.player.length * 100) / 100,
             walking: show.walking, fade: Math.round(show.fade * 1000) / 1000, caption: show.captionAlpha,
             camera: { eye: r(fromSite(c.position)), target: r(fromSite(c.position.clone().addScaledVector(d, 20))), fov: Math.round(c.fov * 10) / 10 } };
}
function showKey(e) {
    if (!show) return;
    const go = (event) => { e.preventDefault(); e.stopImmediatePropagation(); post({ type: 'show', event, why: e.code }); };
    if (play) {
        if (e.code === 'Enter' || e.code === 'PageDown') go('next');
        else if (e.code === 'Escape') { e.preventDefault(); e.stopImmediatePropagation(); stopPlay('Esc'); show.walking = false; show.stop.walk = false; show.posted = true; }
        return;
    }
    if (['ArrowRight', 'Space', 'Enter', 'PageDown', 'ArrowDown', 'KeyN'].includes(e.code)) go('next');
    else if (['ArrowLeft', 'PageUp', 'Backspace', 'ArrowUp', 'KeyP'].includes(e.code)) go('prev');
    else if (e.code === 'Home') go('first');
    else if (e.code === 'End') go('last');
    else if (e.code === 'Escape') go('exit');
}
window.addEventListener('keydown', showKey, true);
window.addEventListener('pointerdown', (e) => { if (show && !play && e.button === 0) post({ type: 'show', event: 'next', why: 'click' }); });
// a stop's hidden layers (a layer and the layers inside it)
function applyHidden() {
    for (const p of parts.values()) for (const m of p.meshes) {
        const l = m.sfLayer || '';
        let shown = true;
        for (const h of hiddenLayers) if (l === h || l.startsWith(h + '::')) { shown = false; break; }
        m.visible = shown;
    }
    drawModel();
}
function setStopLayers(list) {
    const next = new Set((list || []).map(String));
    if ([...next].join('\n') === [...hiddenLayers].join('\n')) return false;
    hiddenLayers = next;
    applyHidden();
    return true;
}
// a stop's ready materials: [match, name] pairs; the match is a layer (and the layers inside it) or an object's name
let stopMaterials = '[]';
function setStopMaterials(list) {
    const key = JSON.stringify(list || []);
    if (key === stopMaterials) return false;
    stopMaterials = key;
    for (const p of parts.values()) for (const m of p.meshes) {
        if (!m.sfOwn) m.sfOwn = m.material;
        let mat = m.sfOwn;
        for (const [match, name] of list || []) {
            const t = String(match).toLowerCase(), l = (m.sfLayer || '').toLowerCase();
            if (l === t || l.startsWith(t + '::') || l.split('::').includes(t) || (m.sfName || '').toLowerCase() === t) {
                try { mat = tidewaterOf(preset(String(name))); mat.sfName = String(name); } catch (e) { note('warning', `the presentation: no ready material ${name}`); }
            }
        }
        if (m.material !== mat) {
            m.material = mat;
            ensureUv(m);
            m.castShadow = !mat.isGlass;
            m.layers.set(mat.isGlass ? LAYERS.TRANSPARENT : LAYERS.OPAQUE);
        }
    }
    drawModel();
    return true;
}

// ---------------------------------------------------------------- the Environment panel
// The window's own panel (top right): the site, the sea, the plants, the time of day, the weather, and a walk. A
// change shows at once; on letting go it is written into the scene's code (the environment block), so it is saved
// with the document, undone with Cmd+Z, and seen by AI. The site, the plants' density and the clouds being off build
// the environment again (a few seconds).
const panel = document.createElement('div');
panel.id = 'envPanel';
panel.innerHTML = `
<button id="envToggle" title="Environment">Environment</button>
<div id="envBody" hidden>
  <label>Site <select data-k="terrain.type"><option value="coast">Coast</option><option value="island">Island</option><option value="inland">Inland</option></select></label>
  <label>Sea to the <select data-k="terrain.seaFacing"><option value="0">north</option><option value="90">east</option><option value="180">south</option><option value="270">west</option></select></label>
  <label class="check"><input type="checkbox" data-k="ocean.on"> Sea</label>
  <label class="check"><input type="checkbox" data-k="vegetation.on"> Plants</label>
  <label>Plants <input type="range" min="0" max="1" step="0.05" data-k="vegetation.density"><span></span></label>
  <label>Trees <select data-k="vegetation.climate"><option value="tropical">Tropical</option><option value="temperate">Temperate</option></select></label>
  <label>Season <select data-k="vegetation.season"><option value="summer">Summer</option><option value="autumn">Autumn</option><option value="spring">Spring</option></select></label>
  <label>Trees' light <input type="range" min="0.6" max="2.2" step="0.05" data-k="vegetation.light"><span></span></label>
  <label>Time <input type="range" min="4.5" max="20.5" step="0.25" data-k="daylight.time"><span></span></label>
  <label>Clouds <input type="range" min="0" max="1" step="0.05" data-k="weather.clouds"><span></span></label>
  <label>Fog <input type="range" min="0" max="1" step="0.05" data-k="weather.fog"><span></span></label>
  <label>Rain <input type="range" min="0" max="1" step="0.05" data-k="weather.rain"><span></span></label>
  <label>Snow <input type="range" min="0" max="1" step="0.05" data-k="weather.snow"><span></span></label>
  <label>Wind <input type="range" min="0" max="20" step="0.5" data-k="weather.wind"><span></span></label>
  <div class="row"><button id="envWalk">Walk</button><button id="envSite" title="Place the building, drag the waterline, shape the ground, plant">Site tools</button></div>
</div>`;
const css = document.createElement('style');
css.textContent = `#envPanel{position:fixed;top:10px;right:10px;z-index:20;font:12px -apple-system,"PingFang SC","Segoe UI",sans-serif;color:#eee}
#envPanel button{background:rgba(24,26,32,.72);color:#eee;border:1px solid rgba(255,255,255,.18);border-radius:5px;padding:4px 10px;cursor:pointer}
#envPanel button:hover{background:rgba(48,52,62,.85)}
#envBody{margin-top:6px;background:rgba(24,26,32,.78);border:1px solid rgba(255,255,255,.12);border-radius:8px;padding:8px 10px;width:230px;display:grid;gap:6px}
#envBody[hidden]{display:none}
#envBody label{display:grid;grid-template-columns:70px 1fr 34px;align-items:center;gap:6px}
#envBody label.check{grid-template-columns:18px 1fr}
#envBody select{grid-column:2/4;background:#2a2d35;color:#eee;border:1px solid #444;border-radius:4px}
#envBody input[type=range]{width:100%}
#envBody span{text-align:right;color:#bbb;font-variant-numeric:tabular-nums}
#envWalk{justify-self:start}
#envBody .row{display:flex;gap:6px}
#siteBar{position:fixed;left:10px;top:10px;z-index:20;font:12px -apple-system,"PingFang SC","Segoe UI",sans-serif;color:#eee;background:rgba(24,26,32,.8);border:1px solid rgba(255,255,255,.14);border-radius:8px;padding:8px 10px;display:grid;gap:6px;width:250px}
#siteBar[hidden]{display:none}
#siteBar .tools{display:grid;grid-template-columns:repeat(3,1fr);gap:4px}
#siteBar button{background:rgba(48,52,62,.85);color:#eee;border:1px solid rgba(255,255,255,.16);border-radius:5px;padding:4px 4px;cursor:pointer}
#siteBar button.on{background:#2f6fd6;border-color:#5b93ef}
#siteBar label{display:grid;grid-template-columns:60px 1fr 40px;align-items:center;gap:6px}
#siteBar span{text-align:right;color:#bbb;font-variant-numeric:tabular-nums}
#siteBar .hint{color:#bbb;line-height:1.35}
#siteBar .foot{display:flex;gap:6px;justify-content:space-between}
#siteBar .place{display:grid;gap:4px}
#siteBar label.erase{display:flex;gap:6px;color:#ddd}
#siteBar select{background:#2a2d35;color:#eee;border:1px solid #444;border-radius:4px}
#siteBar input[type=number]{width:100%;background:#2a2d35;color:#eee;border:1px solid #444;border-radius:4px;padding:2px 4px}`;
document.head.appendChild(css);
document.body.appendChild(panel);
let panelEnv = null;
const getK = (o, k) => k.split('.').reduce((a, x) => (a ? a[x] : undefined), o);
const setK = (o, k, v) => { const ks = k.split('.'); let a = o; for (const x of ks.slice(0, -1)) a = a[x] = a[x] || {}; a[ks[ks.length - 1]] = v; };
const shown = (k, v) => k === 'daylight.time' ? `${Math.floor(v)}:${String(Math.round((v % 1) * 60)).padStart(2, '0')}` : k === 'weather.wind' ? `${v}` : `${Math.round(v * 100)}%`;
function panelFrom(env) {
    panelEnv = JSON.parse(JSON.stringify(env));
    delete panelEnv.vegetation.footprints;
    for (const el of panel.querySelectorAll('[data-k]')) {
        const v = getK(panelEnv, el.dataset.k);
        if (el.type === 'checkbox') el.checked = v !== false;
        else el.value = String(v ?? el.value);
        if (el.nextElementSibling && el.nextElementSibling.tagName === 'SPAN') el.nextElementSibling.textContent = shown(el.dataset.k, Number(el.value));
    }
    const inland = panelEnv.terrain.type === 'inland';
    panel.querySelector('[data-k="ocean.on"]').disabled = inland;
    panel.querySelector('[data-k="terrain.seaFacing"]').disabled = inland;
    panel.querySelector('[data-k="vegetation.season"]').disabled = panelEnv.vegetation.climate !== 'temperate';   // the tropics have none
}
function valueOf(el) { return el.type === 'checkbox' ? el.checked : el.tagName === 'SELECT' && el.dataset.k !== 'terrain.seaFacing' ? el.value : Number(el.value); }
// the scene's code with this environment block in it
function withEnvironment(code, env) {
    const lit = (v, ind) => {
        if (v && typeof v === 'object' && !Array.isArray(v)) {
            const parts = Object.entries(v).map(([k, x]) => `${/^[A-Za-z_$][\w$]*$/.test(k) ? k : JSON.stringify(k)}: ${lit(x, ind + '    ')}`);
            return ind === '' ? `{\n${parts.map((p) => '    ' + p).join(',\n')},\n}` : `{ ${parts.join(', ')} }`;
        }
        return typeof v === 'string' ? `'${v.replace(/\\/g, '\\\\').replace(/'/g, "\\'")}'` : JSON.stringify(v);
    };
    const block = `export const environment = ${lit(env, '')};`;
    const at = code.search(/export\s+const\s+environment\s*=/);
    if (at < 0) {
        const r = code.match(/export\s+const\s+renderer\s*=[^\n]*\n/);
        return r ? code.slice(0, r.index + r[0].length) + '\n' + block + '\n' + code.slice(r.index + r[0].length) : code + '\n' + block + '\n';
    }
    // the object literal after it: braces matched, strings and comments skipped
    let i = code.indexOf('{', at), depth = 0, q = null;
    for (; i < code.length; i++) {
        const c = code[i];
        if (q) { if (c === '\\') i++; else if (c === q) q = null; continue; }
        if (c === '"' || c === "'" || c === '`') { q = c; continue; }
        if (c === '/' && code[i + 1] === '/') { i = code.indexOf('\n', i); if (i < 0) break; continue; }
        if (c === '/' && code[i + 1] === '*') { i = code.indexOf('*/', i + 2) + 1; continue; }
        if (c === '{') depth++;
        else if (c === '}' && --depth === 0) break;
    }
    let end = i + 1;
    if (code[end] === ';') end++;
    return code.slice(0, at) + block + code.slice(end);
}
let writeTimer = null;
async function writeBack() {
    try {
        const r = await fetch(`/scene/current.js?e=${Date.now()}`);
        if (!r.ok) return;
        // the waterline's distance only when the scene gave it: left out, it is sized to the model when built (written
        // as the default 70 m, the water came that much nearer when the file was opened again)
        const out = JSON.parse(JSON.stringify(panelEnv));
        if (!shoreGiven && out.terrain) delete out.terrain.shore;
        const code = withEnvironment(await r.text(), out);
        post({ type: 'environment_edit', code });
    } catch (e) { note('warning', `the Environment panel: ${e.message}`); }
}
panel.querySelector('#envToggle').addEventListener('click', () => { const b = panel.querySelector('#envBody'); b.hidden = !b.hidden; });
panel.querySelector('#envWalk').addEventListener('click', () => { if (built) startPlay({}); });
panel.querySelector('#envSite').addEventListener('click', () => { if (built) siteOpen(!site.on); });
for (const el of panel.querySelectorAll('[data-k]')) {
    el.addEventListener('input', () => {
        if (!panelEnv || !app) return;
        setK(panelEnv, el.dataset.k, valueOf(el));
        if (el.nextElementSibling && el.nextElementSibling.tagName === 'SPAN') el.nextElementSibling.textContent = shown(el.dataset.k, Number(el.value));
        // shown at once where it can be; the rest when written back (built again)
        if (!['terrain.type', 'terrain.seaFacing', 'vegetation.density', 'vegetation.climate'].includes(el.dataset.k)) app.applyLive(merge(panelEnv));
    });
    el.addEventListener('change', () => { clearTimeout(writeTimer); writeTimer = setTimeout(writeBack, 150); });
}
for (const ev of ['pointerdown', 'keydown', 'wheel']) panel.addEventListener(ev, (e) => e.stopPropagation());

// ---------------------------------------------------------------- the Site tools
// Changing the site by hand: the building moved and turned on it, the waterline dragged, the ground raised, lowered and
// flattened, grass, flowers, trees and palms planted or cleared. Each is written into the environment block (terrain.place,
// terrain.shoreline, terrain.shape, vegetation.plants) on letting go: saved with the document, undone with Cmd+Z (or
// this bar's Undo), read and written by AI. The site is then built again (a few seconds); the page keeps the camera and
// the tool. The left button is the tool's; the right button turns the view, the middle one moves it, the wheel zooms.
const SITE_TOOLS = [
    ['move', 'Building', 'Drag the building to move it; buildings grouped in Sophicfire (Group) are dragged one by one, the ground moves them all. Shift + drag left and right turns it; Alt + drag up and down lifts or lowers it. Or type the numbers.'],
    ['shore', 'Waterline', 'Drag the blue line (or a point on it) to where the water should come; Alt + click a point removes it.'],
    ['raise', 'Raise', 'Paint to raise the ground (Strength: metres a dab). The circle is where it ends; half as strong at the dashed one.'],
    ['lower', 'Lower', 'Paint to lower the ground; below the sea it fills with water.'],
    ['flatten', 'Flatten', 'Paint to level the ground at the height where the stroke starts.'],
    ['sand', 'Sand', 'Paint sand on the ground (no grass or trees grow there).'],
    ['earth', 'Earth', 'Paint bare earth on the ground (no grass or trees grow there).'],
    ['rock', 'Rock', 'Paint rock on the ground (no grass or trees grow there). Erase (or Alt) takes rock away, a steep slope\'s too.'],
    ['grass', 'Grass', 'Paint grass.'],
    ['flowers', 'Flowers', 'Paint flowers (low runners with pink flowers).'],
    ['trees', 'Trees', 'Paint trees (the forest grows there).'],
    ['palms', 'Palms', 'Paint palms and beach shrubs.'],
    ['clear', 'Clear', 'Paint to take the plants away (the grass blades too; the ground stays green: paint Sand or Earth for that).'],
];
const site = { on: false, tool: 'move', size: 12, strength: 0.5, drag: null, hover: null, undo: [] };
const siteBar = document.createElement('div');
siteBar.id = 'siteBar';
siteBar.hidden = true;
siteBar.innerHTML = `<b>Site</b>
<div class="tools">${SITE_TOOLS.map(([k, t]) => `<button data-tool="${k}">${t}</button>`).join('')}</div>
<label class="erase" id="siteEraseRow"><input type="checkbox" id="siteErase"> Erase (or hold Alt): take this kind away</label>
<div class="place" id="sitePlace">
  <label>East <input type="number" step="1" data-p="x"><span>m</span></label>
  <label>South <input type="number" step="1" data-p="z"><span>m</span></label>
  <label>Height <input type="number" step="0.1" data-p="y"><span>m</span></label>
  <label>Turn <input type="number" step="5" data-p="turn"><span>°</span></label>
  <label>Pad <select id="sitePad"><option value="grass">Grass</option><option value="sand">Sand</option><option value="earth">Earth</option><option value="site">As the site</option></select><span></span></label>
</div>
<label id="siteSizeRow">Size <input type="range" min="2" max="80" step="1" id="siteSize"><span></span></label>
<label id="siteStrengthRow">Strength <input type="range" min="0.1" max="3" step="0.1" id="siteStrength"><span></span></label>
<div class="hint" id="siteHint"></div>
<div class="foot"><button id="siteUndo">Undo</button><button id="siteDone">Done</button></div>`;
document.body.appendChild(siteBar);
for (const ev of ['pointerdown', 'keydown', 'wheel']) siteBar.addEventListener(ev, (e) => e.stopPropagation());
const siteCanvas = document.createElement('canvas');
siteCanvas.style.cssText = 'position:fixed;left:0;top:0;width:100%;height:100%;pointer-events:none;z-index:10';
document.body.appendChild(siteCanvas);
const placeOf = () => Object.assign({ x: 0, z: 0, y: 0, turn: 0 }, (panelEnv && panelEnv.terrain.place) || {});
function siteSync() {
    for (const b of siteBar.querySelectorAll('[data-tool]')) b.classList.toggle('on', b.dataset.tool === site.tool);
    const size = siteBar.querySelector('#siteSize'), str = siteBar.querySelector('#siteStrength');
    size.value = site.size; str.value = site.strength;
    size.nextElementSibling.textContent = `${site.size} m`;
    str.nextElementSibling.textContent = `${site.strength} m`;
    const brush = !['move', 'shore'].includes(site.tool);
    siteBar.querySelector('#siteSizeRow').style.display = brush ? '' : 'none';
    siteBar.querySelector('#siteStrengthRow').style.display = ['raise', 'lower'].includes(site.tool) ? '' : 'none';
    siteBar.querySelector('#sitePlace').style.display = site.tool === 'move' ? '' : 'none';
    siteBar.querySelector('#siteEraseRow').style.display = ['grass', 'flowers', 'trees', 'palms', 'sand', 'earth', 'rock'].includes(site.tool) ? '' : 'none';
    siteBar.querySelector('#siteErase').checked = !!site.erase;
    siteBar.querySelector('#sitePad').value = (panelEnv && panelEnv.terrain.padCover) || 'grass';
    const pl = placeOf();
    for (const el of siteBar.querySelectorAll('[data-p]')) if (document.activeElement !== el) el.value = String(round(Number(pl[el.dataset.p]) || 0));
    siteBar.querySelector('#siteHint').textContent = (SITE_TOOLS.find((t) => t[0] === site.tool) || [])[2] || '';
    siteBar.querySelector('#siteUndo').disabled = !site.undo.length;
}
function siteHintNow(text) { siteBar.querySelector('#siteHint').textContent = text || (SITE_TOOLS.find((t) => t[0] === site.tool) || [])[2] || ''; }
function siteOpen(on) {
    site.house = null;
    site.on = !!on && built && !play && !show;
    siteBar.hidden = !site.on;
    if (site.on) { panel.querySelector('#envBody').hidden = true; stopFollowing(); }
    siteSync();
}
siteBar.querySelector('.tools').addEventListener('click', (e) => { const t = e.target.dataset && e.target.dataset.tool; if (t) { site.tool = t; siteSync(); } });
siteBar.querySelector('#siteSize').addEventListener('input', (e) => { site.size = Number(e.target.value); siteSync(); });
siteBar.querySelector('#siteStrength').addEventListener('input', (e) => { site.strength = Number(e.target.value); siteSync(); });
siteBar.querySelector('#siteDone').addEventListener('click', () => siteOpen(false));
siteBar.querySelector('#siteErase').addEventListener('change', (e) => { site.erase = e.target.checked; });
siteBar.querySelector('#sitePad').addEventListener('change', (e) => {
    const before = siteSnapshot();
    if (e.target.value === 'grass') delete panelEnv.terrain.padCover; else panelEnv.terrain.padCover = e.target.value;
    site.undo.push(before);
    siteCommit();
});
for (const el of siteBar.querySelectorAll('[data-p]')) {
    el.addEventListener('input', () => { const pl = placeOf(); pl[el.dataset.p] = Number(el.value) || 0; app.setPlace(pl); });
    el.addEventListener('change', () => {
        const before = siteSnapshot();
        const pl = placeOf();
        pl[el.dataset.p] = round(Number(el.value) || 0);
        panelEnv.terrain.place = pl;
        site.undo.push(before);
        siteCommit();
    });
}
siteBar.querySelector('#siteUndo').addEventListener('click', () => {
    const last = site.undo.pop();
    if (!last || !panelEnv) return;
    if (last.house) {
        // only where the tool left it: moved since in Sophicfire (or its own Undo), it is left alone
        const h = parts.get(last.house.ids[0]) && houseOf(last.house.ids[0]);
        const c = h && h.box.getCenter(new Vector3());
        if (c && Math.hypot(c.x - last.house.at[0], c.y - last.house.at[1], c.z - last.house.at[2]) < 0.02) housePost(last.house.ids, last.house.back, last.house.name);
        else { say('That building has been changed since: not moved back.'); setTimeout(() => say(''), 4000); }
        siteSync();
        return;
    }
    panelEnv.terrain.place = last.place; panelEnv.terrain.shoreline = last.shoreline; panelEnv.terrain.shape = last.shape; panelEnv.terrain.cover = last.cover; panelEnv.terrain.padCover = last.padCover;
    panelEnv.vegetation.plants = last.plants;
    for (const o of [panelEnv.terrain, panelEnv.vegetation]) for (const k of Object.keys(o)) if (o[k] === undefined) delete o[k];
    siteCommit();
});
const round = (v, d = 10) => Math.round(v * d) / d;
// what the Site tools change, kept before each change (the bar's Undo)
const siteSnapshot = () => JSON.parse(JSON.stringify({ place: panelEnv.terrain.place, shoreline: panelEnv.terrain.shoreline, shape: panelEnv.terrain.shape, cover: panelEnv.terrain.cover, padCover: panelEnv.terrain.padCover, plants: panelEnv.vegetation.plants }));
// a change made: applied here at once (in place), then written into the scene's code (saved, undone with Cmd+Z, read
// by AI); the page does not load again
function siteCommit() {
    siteSync();
    const env = merge(panelEnv);
    say('Updating the site…');
    // let the message show before the work
    requestAnimationFrame(() => setTimeout(() => {
        try { applyEdits(env); } catch (e) { note('error', errText(e)); }
        say('');
        clearTimeout(writeTimer);
        writeBack();
    }, 0));
}
// kept over the page loading again (another site type, other clouds): the camera, the tool, the Undo list
function siteKeep() {
    try {
        const c = app && app.camera;
        const d = c ? c.getWorldDirection(new Vector3()) : null;
        sessionStorage.setItem('sfSite', JSON.stringify({ time: Date.now(), on: site.on, tool: site.tool, size: site.size, strength: site.strength, undo: site.undo.slice(-30), follow,
            camera: c ? { eye: c.position.toArray(), target: c.position.clone().addScaledVector(d, 30).toArray(), fov: c.fov } : null }));
    } catch (e) { /* no storage */ }
}
function siteResume() {
    let k = null;
    try { k = JSON.parse(sessionStorage.getItem('sfSite') || 'null'); sessionStorage.removeItem('sfSite'); } catch (e) { k = null; }
    if (!k || Date.now() - k.time > 60000) return;
    Object.assign(site, { tool: k.tool || site.tool, size: k.size || site.size, strength: k.strength || site.strength, undo: k.undo || [] });
    if (k.follow === false) follow = false;
    if (k.camera && !follow) app.setView(k.camera);
    if (k.on) siteOpen(true);
}
// the point of the ground (or the sea) under the mouse
function groundHit(e) {
    const cam = app.camera, rect = app.engine.canvas.getBoundingClientRect();
    const nx = ((e.clientX - rect.left) / rect.width) * 2 - 1, ny = -(((e.clientY - rect.top) / rect.height) * 2 - 1);
    const o = cam.position.clone();
    const dir = new Vector3(nx, ny, 0.5).unproject(cam).sub(o).normalize();
    const h = (p) => Math.max(app.terrainData.heightAt(p.x, p.z), app.seaOn ? 0 : -1e9);
    let t = 0, step = 0.5;
    for (let i = 0; i < 4000 && t < 3000; i++) {
        const p = o.clone().addScaledVector(dir, t);
        if (p.y <= h(p)) {
            let a = Math.max(0, t - step), b = t;
            for (let j = 0; j < 12; j++) { const m = (a + b) / 2; const q = o.clone().addScaledVector(dir, m); if (q.y <= h(q)) b = m; else a = m; }
            const q = o.clone().addScaledVector(dir, b);
            return new Vector3(q.x, h(q), q.z);
        }
        t += step;
        step = Math.min(8, 0.5 + t * 0.01);
    }
    return null;
}
const toScreen = (x, y, z) => {
    const v = new Vector3(x, y, z);
    if (v.clone().applyMatrix4(app.camera.matrixWorldInverse).z > -app.camera.near) return null;   // behind the eye: it would land on the picture, mirrored
    v.project(app.camera);
    if (v.z > 1 || v.z < -1) return null;
    return [(v.x + 1) / 2 * window.innerWidth, (1 - v.y) / 2 * window.innerHeight];
};
const siteGround = (x, z) => Math.max(app.terrainData.heightAt(x, z), 0) + 0.15;
function drawCircle(ctx, x, z, r, colour, dash) {
    ctx.beginPath();
    ctx.setLineDash(dash ? [6, 5] : []);
    let open = true;
    for (let i = 0; i <= 64; i++) {
        const a = (i / 64) * Math.PI * 2, px = x + Math.cos(a) * r, pz = z + Math.sin(a) * r;
        const q = toScreen(px, siteGround(px, pz), pz);
        if (!q) { open = true; continue; }
        if (open) ctx.moveTo(q[0], q[1]); else ctx.lineTo(q[0], q[1]);
        open = false;
    }
    ctx.strokeStyle = colour;
    ctx.stroke();
    ctx.setLineDash([]);
}
function shorePoints() { return (panelEnv && Array.isArray(panelEnv.terrain.shoreline)) ? panelEnv.terrain.shoreline : []; }
function siteDraw() {
    const w = window.innerWidth, h = window.innerHeight, dpr = window.devicePixelRatio || 1;
    if (siteCanvas.width !== Math.round(w * dpr)) { siteCanvas.width = Math.round(w * dpr); siteCanvas.height = Math.round(h * dpr); }
    const ctx = siteCanvas.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    if (!site.on || !app) return;
    ctx.lineWidth = 2;
    const t = site.tool;
    if (t === 'move') {
        const env = merge(panelEnv);
        const d = site.drag && site.drag.kind === 'move' ? site.drag : null;
        if (d) env.terrain.place = d.place;
        const hd = site.drag && site.drag.kind === 'house' ? site.drag : null;
        const hh = hd ? hd.house : site.house;
        if (hh) {
            ctx.beginPath();
            let gap = true;
            const cs = houseCorners(hh, hd);
            for (let i = 0; i <= 4; i++) {
                const c = cs[i % 4], q = toScreen(c[0], Math.max(c[1], siteGround(c[0], c[2])), c[2]);
                if (!q) { gap = true; continue; }
                if (gap) ctx.moveTo(q[0], q[1]); else ctx.lineTo(q[0], q[1]);
                gap = false;
            }
            ctx.strokeStyle = 'rgba(255,214,80,.95)';
            ctx.lineWidth = 3;
            ctx.stroke();
        } else for (const f of footprintsOn(env)) drawCircle(ctx, f.x, f.z, f.r, 'rgba(255,214,80,.95)');
    } else if (t === 'shore') {
        const td = app.terrainData;
        if (!td.hasSea) return;
        const c = app.modelTurn.position;
        const line = td.waterline(c.x - 700, c.x + 700, 5);
        ctx.beginPath();
        let open = true;
        for (const [x, z] of line) {
            const q = toScreen(x, 0.2, z);
            if (!q) { open = true; continue; }
            if (open) ctx.moveTo(q[0], q[1]); else ctx.lineTo(q[0], q[1]);
            open = false;
        }
        ctx.strokeStyle = 'rgba(80,200,255,.95)';
        ctx.lineWidth = 3;
        ctx.stroke();
        for (const [x, z] of (site.drag && site.drag.pts) || shorePoints()) {
            const q = toScreen(x, 0.2, z);
            if (!q) continue;
            ctx.beginPath(); ctx.arc(q[0], q[1], 6, 0, Math.PI * 2);
            ctx.fillStyle = '#fff'; ctx.fill(); ctx.strokeStyle = '#1b6fd6'; ctx.lineWidth = 2; ctx.stroke();
        }
    } else {
        const colour = (site.erase || (site.drag && site.drag.erase)) && ['grass', 'flowers', 'trees', 'palms', 'sand', 'earth', 'rock'].includes(t) ? '#ff5a5a' : { sand: '#f2deb0', earth: '#b07a4a', rock: '#9a9a9a', raise: '#ffb24a', lower: '#5aa9ff', flatten: '#e0e0e0', grass: '#7ee06a', flowers: '#ff7ad1', trees: '#3fbf5a', palms: '#d6e05a', clear: '#ff5a5a' }[t] || '#fff';
        if (site.drag && site.drag.dabs && !['raise', 'lower', 'flatten'].includes(t)) for (const d of site.drag.dabs) drawCircle(ctx, d[0], d[1], site.size, colour + '88');
        if (site.hover) {
            drawCircle(ctx, site.hover.x, site.hover.z, site.size, colour);
            drawCircle(ctx, site.hover.x, site.hover.z, site.size * 0.64, colour, true);
        }
    }
}
// the waterline drawn as it would run with these points
function siteShorePreview(pts) {
    const s = app.terrainData.site;
    s.shoreline = pts;
    s._keys = null;
    s._offTable = null;
}
// a ground stroke shown at once: the heights changed here and on the GPU (normals and shading follow on letting go)
function liveStroke(st) {
    const r = app.terrainData.applyStroke(st);
    if (r) app.terrainGPU.refreshHeights(r.i0, r.j0, r.i1, r.j1);
}
function sitePointerDown(e) {
    if (!site.on || e.button !== 0 || e.target !== app.engine.canvas) return;
    const p = groundHit(e);
    if (!p) return;
    try { app.engine.canvas.setPointerCapture(e.pointerId); } catch (err) { /* not captured */ }
    stopFollowing();
    const t = site.tool;
    const at = t === 'move' && !house.lifted ? houseAt(e) : null;
    if (t === 'move' && house.lifted) return;   // the last one is still being put down
    if (at) {
        const g = levelHit(e, at.y);
        site.drag = { kind: 'house', house: at.h, y: at.y, x0: g ? g.x : p.x, z0: g ? g.z : p.z, sx: e.clientX, sy: e.clientY, by: { x: 0, y: 0, z: 0 }, turn: 0 };
    } else if (t === 'move') {
        const pl = placeOf();
        site.drag = { kind: 'move', x0: p.x, z0: p.z, sx: e.clientX, sy: e.clientY, start: pl, place: Object.assign({}, pl), before: siteSnapshot() };
    } else if (t === 'shore') {
        const pts = shorePoints().map((q) => q.slice());
        let near = -1;
        pts.forEach(([x, z], i) => { const q = toScreen(x, 0.2, z); if (q && Math.hypot(q[0] - e.clientX, q[1] - e.clientY) < 14) near = i; });
        if (near >= 0 && e.altKey) {
            site.undo.push(siteSnapshot());
            pts.splice(near, 1);
            if (pts.length) panelEnv.terrain.shoreline = pts; else delete panelEnv.terrain.shoreline;
            siteCommit();
            return;
        }
        if (near < 0) {
            // a new point where the line was grabbed, in order along it
            pts.push([round(p.x), round(p.z)]);
            near = pts.length - 1;
        }
        site.drag = { kind: 'shore', index: near, pts, before: siteSnapshot() };
        siteShorePreview(pts);
    } else {
        const before = siteSnapshot();
        const level = app.terrainData.heightAt(p.x, p.z);
        site.drag = { kind: 'paint', dabs: [], level, before, erase: !!site.erase || e.altKey };
        siteDab(p);
    }
    e.preventDefault();
}
function siteDab(p) {
    const d = site.drag, t = site.tool, r = site.size;
    d.dabs.push([p.x, p.z]);
    if (['raise', 'lower', 'flatten'].includes(t)) {
        const st = t === 'flatten' ? [round(p.x), round(p.z), r, null, round(d.level, 100)] : [round(p.x), round(p.z), r, round(t === 'raise' ? site.strength : -site.strength, 100)];
        (d.strokes = d.strokes || []).push(st);
        liveStroke(st);
    }
}
function sitePointerMove(e) {
    if (!site.on || !app) return;
    // the button let go where the page did not hear it: the stroke ends here
    if (site.drag && e.buttons === 0) { sitePointerUp(); return; }
    const d = site.drag;
    if (d && d.kind === 'house') {
        if (!d.up && Math.hypot(e.clientX - d.sx, e.clientY - d.sy) < 3) return;   // a click is no move
        if (e.shiftKey) d.turn = round((e.clientX - d.sx) * 0.4, 1);
        else if (e.altKey) d.by.y = round(-(e.clientY - d.sy) * 0.05, 100);
        else { const q = levelHit(e, d.y); if (q) { d.by.x = round(q.x - d.x0); d.by.z = round(q.z - d.z0); } }
        if (!d.up) { d.up = true; houseLift(d.house); }
        houseShow(d);
        siteHintNow(`${d.house.name}: ${d.by.x} m east, ${d.by.z} m south, ${d.by.y} m up, turned ${d.turn}°`);
        return;
    }
    if (!d && site.tool === 'move' && e.buttons === 0 && e.target === app.engine.canvas) {
        // which building a drag would move, ten times a second at most
        if (performance.now() - (site.looked || 0) > 100) {
            site.looked = performance.now();
            const was = site.house && site.house.group, a = house.lifted ? null : houseAt(e);
            site.house = a && a.h;
            if ((site.house && site.house.group) !== was) siteHintNow(site.house ? `${site.house.name}: drag to move this building by itself.` : '');
        }
    }
    if (d && d.kind === 'move') {
        const pl = Object.assign({}, d.start);
        if (e.shiftKey) pl.turn = round((Number(d.start.turn) || 0) + (e.clientX - d.sx) * 0.4, 1);
        else if (e.altKey) pl.y = round((Number(d.start.y) || 0) - (e.clientY - d.sy) * 0.05, 100);
        else {
            const p = groundHit(e);
            if (p) { pl.x = round((Number(d.start.x) || 0) + p.x - d.x0); pl.z = round((Number(d.start.z) || 0) + p.z - d.z0); }
        }
        d.place = pl;
        app.setPlace(pl);
        for (const el of siteBar.querySelectorAll('[data-p]')) el.value = String(round(Number(pl[el.dataset.p]) || 0));
        return;
    }
    const p = groundHit(e);
    site.hover = p ? { x: p.x, z: p.z } : null;
    if (!d || !p) return;
    if (d.kind === 'shore') {
        d.pts[d.index] = [round(p.x), round(p.z)];
        siteShorePreview(d.pts);
    } else if (d.kind === 'paint') {
        const last = d.dabs[d.dabs.length - 1];
        if (Math.hypot(p.x - last[0], p.z - last[1]) >= site.size * 0.3) siteDab(p);
    }
}
function sitePointerUp() {
    const d = site.drag;
    site.drag = null;
    if (d && d.kind === 'house') {
        site.house = null;
        if (d.up) {
            if (!d.by.x && !d.by.y && !d.by.z && !d.turn) houseDown();
            else {
                const { m } = houseMatrix(d.house, d.by, d.turn), c = d.house.box.getCenter(new Vector3()).applyMatrix4(new Matrix4().fromArray(m));
                house.entry = { house: { ids: d.house.ids, name: d.house.name, back: Array.from(new Matrix4().fromArray(m).invert().elements), at: c.toArray() } };
                site.undo.push(house.entry);
                housePost(d.house.ids, m, d.house.name);
            }
        }
        siteSync();
        return;
    }
    if (!d || !panelEnv) return;
    const T = panelEnv.terrain;
    if (d.kind === 'move') {
        const a = d.start, b = d.place;
        if (['x', 'y', 'z', 'turn'].every((k) => (Number(a[k]) || 0) === (Number(b[k]) || 0))) return;
        b.turn = round(((Number(b.turn) || 0) + 540) % 360 - 180, 1);
        T.place = b;
    } else if (d.kind === 'shore') {
        T.shoreline = d.pts;
    } else {
        const t = site.tool;
        if (d.strokes) T.shape = (Array.isArray(T.shape) ? T.shape : []).concat(d.strokes);
        else if (['sand', 'earth', 'rock'].includes(t)) T.cover = (Array.isArray(T.cover) ? T.cover : []).concat(d.dabs.map(([x, z]) => [d.erase ? 'no-' + t : t, round(x), round(z), site.size]));
        else {
            const kind = d.erase && t !== 'clear' ? 'no-' + t : t;
            panelEnv.vegetation.plants = (Array.isArray(panelEnv.vegetation.plants) ? panelEnv.vegetation.plants : []).concat(d.dabs.map(([x, z]) => [kind, round(x), round(z), site.size]));
            if (panelEnv.vegetation.on === false) panelEnv.vegetation.on = true;
        }
    }
    site.undo.push(d.before);
    siteCommit();
}
window.addEventListener('pointerdown', sitePointerDown);
window.addEventListener('pointermove', sitePointerMove);
window.addEventListener('pointerup', sitePointerUp);
window.addEventListener('pointercancel', sitePointerUp);
window.addEventListener('blur', () => { if (site.drag) sitePointerUp(); orbit.drag = null; });
window.addEventListener('keydown', (e) => { if (site.on && e.code === 'Escape') siteOpen(false); });

// ---------------------------------------------------------------- turning the camera with the mouse
// As the ordinary page's OrbitControls: left drag turns round a point ahead, right drag (or Shift) moves sideways,
// the wheel goes nearer or farther. Not while walking or in a presentation. The first touch stops following the
// viewport (the window's Follow viewport box is unticked, as in the ordinary page).
const orbit = { drag: null, target: null, pickCache: null };
// What is under the mouse: the nearest of the building (its triangles, in the model's own frame, boxes first) and the
// ground or the sea. The view turns round it, moves with it and zooms toward it, as in a modeling viewport.
const meshBoxes = new WeakMap();
function boxOf(g) {
    let b = meshBoxes.get(g);
    if (b) return b;
    const p = g.attributes.position.array;
    b = [Infinity, Infinity, Infinity, -Infinity, -Infinity, -Infinity];
    for (let i = 0; i < p.length; i += 3) for (let c = 0; c < 3; c++) { if (p[i + c] < b[c]) b[c] = p[i + c]; if (p[i + c] > b[c + 3]) b[c + 3] = p[i + c]; }
    meshBoxes.set(g, b);
    return b;
}
function rayBox(o, d, b) {
    let t0 = 0, t1 = Infinity;
    for (let c = 0; c < 3; c++) {
        const inv = 1 / d[c];
        let a = (b[c] - o[c]) * inv, z = (b[c + 3] - o[c]) * inv;
        if (a > z) [a, z] = [z, a];
        t0 = Math.max(t0, a); t1 = Math.min(t1, z);
        if (t1 < t0) return Infinity;
    }
    return t0;
}
let pickedId = null;   // the object pickModel found last
function pickModel(origin, dir) {
    pickedId = null;
    if (!app || !parts.size) return Infinity;
    app.modelTurn.updateMatrixWorld(true);
    const inv = new THREE.Matrix4().fromArray(app.model.matrixWorld.elements).invert();
    const o3 = new THREE.Vector3(origin.x, origin.y, origin.z).applyMatrix4(inv);
    const d3 = new THREE.Vector3(dir.x, dir.y, dir.z).transformDirection(inv);
    const o = [o3.x, o3.y, o3.z], d = [d3.x, d3.y, d3.z];
    let best = Infinity;
    for (const [partId, pt] of parts) for (const mesh of pt.meshes) {
        if (!mesh.visible) continue;
        const g = mesh.geometry;
        if (rayBox(o, d, boxOf(g)) >= best) continue;
        const P = g.attributes.position.array, I = g.index ? g.index.array : null;
        const n = I ? I.length : P.length / 3;
        for (let k = 0; k < n; k += 3) {
            const ia = (I ? I[k] : k) * 3, ib = (I ? I[k + 1] : k + 1) * 3, ic = (I ? I[k + 2] : k + 2) * 3;
            const e1x = P[ib] - P[ia], e1y = P[ib + 1] - P[ia + 1], e1z = P[ib + 2] - P[ia + 2];
            const e2x = P[ic] - P[ia], e2y = P[ic + 1] - P[ia + 1], e2z = P[ic + 2] - P[ia + 2];
            const px = d[1] * e2z - d[2] * e2y, py = d[2] * e2x - d[0] * e2z, pz = d[0] * e2y - d[1] * e2x;
            const det = e1x * px + e1y * py + e1z * pz;
            if (Math.abs(det) < 1e-12) continue;
            const f = 1 / det;
            const sx = o[0] - P[ia], sy = o[1] - P[ia + 1], sz = o[2] - P[ia + 2];
            const u = f * (sx * px + sy * py + sz * pz);
            if (u < 0 || u > 1) continue;
            const qx = sy * e1z - sz * e1y, qy = sz * e1x - sx * e1z, qz = sx * e1y - sy * e1x;
            const v = f * (d[0] * qx + d[1] * qy + d[2] * qz);
            if (v < 0 || u + v > 1) continue;
            const t = f * (e2x * qx + e2y * qy + e2z * qz);
            if (t > 1e-4 && t < best) { best = t; pickedId = partId; }
        }
    }
    return best;
}
function rayOf(e) {
    const cam = app.camera, rect = app.engine.canvas.getBoundingClientRect();
    const nx = ((e.clientX - rect.left) / rect.width) * 2 - 1, ny = -(((e.clientY - rect.top) / rect.height) * 2 - 1);
    const o = cam.position.clone();
    return { o, d: new Vector3(nx, ny, 0.5).unproject(cam).sub(o).normalize() };
}
function pickAt(e) {
    const { o, d } = rayOf(e);
    const tm = pickModel(o, d);
    const g = groundHit(e);
    const tg = g ? g.distanceTo(o) : Infinity;
    const t = Math.min(tm, tg);
    if (!Number.isFinite(t)) return null;
    return o.clone().addScaledVector(d, t);
}
function stopFollowing() { if (follow) { follow = false; post({ type: 'user_camera' }); } }
function setEyeDir(eye, dir) {
    const g = groundAt(eye.x, eye.z) + 0.3;
    if (eye.y < g) eye.y = g;
    const t = eye.clone().addScaledVector(dir, 10);
    app.setView({ eye: [eye.x, eye.y, eye.z], target: [t.x, t.y, t.z], fov: app.camera.fov });
}
window.addEventListener('pointerdown', (e) => {
    if (!built || play || show || e.target !== app.engine.canvas) return;
    if (site.on && e.button === 0) return;
    const pan = site.on ? e.button === 1 || e.shiftKey : e.button === 2 || e.button === 1 || e.shiftKey;
    const c = app.camera;
    // the point to turn round and to move with: what is under the mouse, else as far ahead as the last one
    let pivot = pickAt(e);
    if (!pivot) pivot = c.position.clone().addScaledVector(c.getWorldDirection(new Vector3()), orbit.target ? orbit.target.distanceTo(c.position) : 30);
    orbit.target = pivot;
    orbit.drag = { x: e.clientX, y: e.clientY, pan, depth: Math.max(0.5, pivot.clone().sub(c.position).dot(c.getWorldDirection(new Vector3()))) };
    stopFollowing();
});
// the middle button pans: never the browser's own middle-button scrolling (Windows)
window.addEventListener('mousedown', (e) => { if (e.button === 1) e.preventDefault(); });
window.addEventListener('pointerup', () => { orbit.drag = null; });
window.addEventListener('pointercancel', () => { orbit.drag = null; });
window.addEventListener('contextmenu', (e) => { if (e.target === app?.engine?.canvas) e.preventDefault(); });
window.addEventListener('pointermove', (e) => {
    const d = orbit.drag;
    if (!d || play || show) return;
    if (e.buttons === 0) { orbit.drag = null; return; }
    const dx = e.clientX - d.x, dy = e.clientY - d.y;
    d.x = e.clientX; d.y = e.clientY;
    const c = app.camera, P = orbit.target;
    const fwd = c.getWorldDirection(new Vector3());
    const up = new Vector3(0, 1, 0);
    const right = new Vector3().crossVectors(fwd, up).normalize();
    if (d.pan) {
        // the point grabbed stays under the mouse
        const per = (2 * d.depth * Math.tan((c.fov * Math.PI) / 360)) / window.innerHeight;
        const camUp = new Vector3().crossVectors(right, fwd).normalize();
        const move = right.multiplyScalar(-dx * per).add(camUp.multiplyScalar(dy * per));
        P.add(move);
        setEyeDir(c.position.clone().add(move), fwd);
        return;
    }
    // turn round the point: about the vertical through it, then about the view's horizontal axis
    const yaw = -dx * 0.005, pitchWanted = -dy * 0.005;
    const pitchNow = Math.asin(Math.max(-1, Math.min(1, fwd.y)));
    const pitch = Math.max(-1.5 - pitchNow, Math.min(1.5 - pitchNow, pitchWanted));
    const rot = (v) => v.applyAxisAngle(up, yaw).applyAxisAngle(right.clone().applyAxisAngle(up, yaw), pitch);
    const eye = rot(c.position.clone().sub(P)).add(P);
    const dir = rot(fwd.clone()).normalize();
    setEyeDir(eye, dir);
});
window.addEventListener('wheel', (e) => {
    if (!built || play || show || e.target !== app.engine.canvas) return;
    e.preventDefault();
    stopFollowing();
    const c = app.camera;
    // toward the point under the mouse (looked up again when the mouse moved or a moment passed), a share of the way
    const now = performance.now(), pc = orbit.pickCache;
    let P = pc && Math.hypot(pc.x - e.clientX, pc.y - e.clientY) < 4 && now - pc.time < 400 ? pc.p : null;
    if (!P) {
        P = pickAt(e);
        if (!P) { const { o, d } = rayOf(e); P = o.clone().addScaledVector(d, 60); }
        orbit.pickCache = { x: e.clientX, y: e.clientY, time: now, p: P };
    }
    orbit.pickCache.time = now;
    const off = c.position.clone().sub(P);
    const dist = off.length();
    const k = Math.exp(Math.max(-0.4, Math.min(0.4, e.deltaY * 0.0015)));
    const len = Math.max(0.4, Math.min(4000, dist * k));
    orbit.target = P;
    setEyeDir(P.clone().add(off.setLength(len)), c.getWorldDirection(new Vector3()));
}, { passive: false });

const ready = async () => { if (building) await building; if (!built) throw new Error('The environment is not built.'); };
const noPhysics = () => { throw new Error('Physics runs in the ordinary scenes (Studio, Daylight, Waterfront, Night or a scene of your own), not in an environment scene.'); };
const notHere = (what) => { throw new Error(`${what} is not available in an environment scene yet.`); };

// size a picture or a video takes: the canvas at w x h until end()
let framing = null;
function setOutputSize(w, h) {
    const e = app.engine;
    e.canvas.width = Math.max(1, Math.floor(w));
    e.canvas.height = Math.max(1, Math.floor(h));
    e.camera.aspect = w / h;
    e.camera.updateProjectionMatrix();
    FrameUniforms.fields.outputResolution.value.set(e.canvas.width, e.canvas.height);
    for (const f of e.onResize) f(w, h);
}

window.sfHost = {
    async live() { await syncLive(); return { objects: parts.size, triangles: [...parts.values()].reduce((a, p) => a + p.triangles, 0) }; },
    movedObjects(r) { return houseMoved(r); },
    camera(c) { lastCamera = c; if ((follow || c.force) && app && !play) applyCamera(c); return true; },
    follow(on) { follow = !!on; return follow; },
    state(s) { if (s && s.views) views = s.views; return true; },
    view(name) {
        const v = views.find((x) => x.name === name);
        if (!v || !app) return false;
        follow = false;
        applyCamera(v);
        return true;
    },
    async scene(version) { return await loadScene(version); },
    status() {
        const s = app && app.engine ? [app.engine.canvas.width, app.engine.canvas.height] : [0, 0];
        return {
            fps: app ? Math.round(app.fps * 10) / 10 : 0, objects: parts.size, triangles: [...parts.values()].reduce((a, p) => a + p.triangles, 0),
            drawCalls: 0, renderer: 'environment', backend: 'webgpu', loading: built ? loading : { done: 0, total: 1, building: busy.textContent },
            physicsBuilding: null, scene: sceneName, sceneError, duration, lastError, log: log.slice(-30),
            firstFrameMs: null, memory: null, follow, parallel: false, size: s, hidden: document.hidden, missingImages: [], imagesLoading: 0,
            sceneGeometry: null, environment: app ? { built, buildSeconds: app.buildSeconds, settings: app.settings, terrain: app.env.terrain, weather: app.weatherNow, vegetation: app.vegetation ? { on: true, density: app.env.vegetation.density } : { on: false }, sea: app.seaOn, offset: offset.toArray(), gpu: { pipelines: app.engine.meshRenderer.pipelines.size, materials: made.materials, objects: made.objects, modelDraws: batches ? batches.count : 0, modelMaterials: batches ? batches.materials.size : 0 }, scale: app.scaleNow, measured, eye: app.camera.position.toArray().map((x) => Math.round(x * 100) / 100) } : null,
        };
    },
    // The clouds and the temporal anti-aliasing build up over frames: at a new size they are drawn a while first.
    async begin(w, h) {
        await ready();
        framing = { w, h };
        app.holdBestScale(true);   // pictures and videos at the best scale, not the automatic one
        setOutputSize(w, h);
        for (let i = 0; i < 32; i++) {
            app.frame(1 / 60);
            if (i % 8 === 7) await app.idle();
        }
        return true;
    },
    frame(t, dt) {
        if (!framing) throw new Error('begin first');
        app.frame(dt || 1 / 60);
        return app.weather.composite(app.engine.canvas, arguments[2] || 'image/png', arguments[3] || 0.92, show ? [capCanvas] : []);
    },
    end() { framing = null; if (app) { app.holdBestScale(false); app.engine.resize(); } return true; },
    async picture(w, h) {
        await this.begin(w, h);
        try { return this.frame(0, 0, 'image/png'); } finally { this.end(); }
    },
    duration() { return duration; },
    setDuration(s) { duration = s; return duration; },
    materials() {
        // the groups as the ordinary page gives them: which material, from where (the panel, the automatic rules, the
        // colour), why, how many objects and triangles, examples
        const chosen = new Map();
        for (const [id, p] of parts) for (const m of p.meshes) {
            const mat = m.material, k = mat.sfName + '|' + (mat.sfSource || 'colour');
            let g = chosen.get(k);
            if (!g) chosen.set(k, g = { rule: mat.sfName, source: mat.sfSource || 'colour', whys: new Set(), ids: new Set(), triangles: 0, names: new Set(), layers: new Set(), mat });
            g.ids.add(id);
            g.triangles += m.geometry.index ? m.geometry.index.count / 3 : 0;
            if (mat.sfWhy && g.whys.size < 3) g.whys.add(mat.sfWhy);
            if (g.names.size < 4 && (p.name || m.sfName)) g.names.add(p.name || m.sfName);
            if (g.layers.size < 4) g.layers.add(m.sfLayer || '');
        }
        const told = (mat) => {
            const d = { roughness: +(+mat.roughness).toFixed(2), metalness: +(+mat.metalness).toFixed(2) };
            if (mat.isGlass) d.glass = true;
            const maps = Object.keys(mat.bindings || {}).map((k) => ({ sfMap: 'colour', sfRough: 'roughness', sfAlpha: 'holes' })[k]).filter(Boolean);
            if (maps.length) d.textures = maps;
            return d;
        };
        const groups = [...chosen.values()].sort((a, b) => b.triangles - a.triangles).map((g) => ({
            rule: g.rule, source: g.source, why: [...g.whys].join('; '), objects: g.ids.size, triangles: Math.round(g.triangles), names: [...g.names], layers: [...g.layers],
            material: told(g.mat), ids: g.ids.size <= 12 ? [...g.ids] : undefined }));
        // the materials chosen from what a part is, not from a material's name (as the ordinary page lists them)
        const unsure = new Map();
        for (const [id, p] of parts) for (const m of p.meshes) {
            const by = m.material.sfGuess;
            if (!by) continue;
            const k = m.material.sfName + '|' + by;
            let u = unsure.get(k);
            if (!u) unsure.set(k, u = { material: m.material.sfName, by, ids: new Set(), examples: new Set() });
            u.ids.add(id);
            if (u.examples.size < 4 && (p.name || m.sfName)) u.examples.add(p.name || m.sfName);
        }
        const guessed = [...unsure.values()].map((u) => ({ material: u.material, by: u.by, objects: u.ids.size, examples: [...u.examples], ids: [...u.ids].slice(0, 40) }))
            .sort((a, b) => b.objects - a.objects);
        return { auto: true, groups, guessed, layers: [], presets: Object.keys(presets), environment: app ? app.env : null,
                 note: 'An environment scene uses the render window\'s material library (the Materials panel, then the automatic rules), with the library\'s drawn textures (colour, roughness, holes) laid in metres along the surface; the user\'s own images and normal maps are not drawn here yet.' };
    },
    chosenFor() { return []; },
    sceneGeometry() { return { added: 0, count: 0, names: [], objects: [] }; },
    sceneGeometryExport() { return { forms: [] }; },
    sceneAdded() { return { added: 0, count: 0, names: [], objects: [] }; },
    cameraNow() { if (!app) return null; const c = app.camera; const d = c.getWorldDirection(new Vector3()); return { eye: fromSite(c.position), target: fromSite(c.position.clone().add(d)), fov: c.fov }; },
    play(o) {
        if (!built) throw new Error('The environment is not built yet.');
        o = o || {};
        if (o.mode === 'scene') notHere('A scene\'s own interactive mode');
        startPlay(o);
        return playState();
    },
    playState() { return playState(); },
    stop() { stopPlay('host'); return playState(); },
    // The walker moved by `seconds` with these keys held, in fixed steps (for AI and tests); `turn` degrees left first.
    walkFor(seconds, keys, turn) {
        if (!play) return { error: 'not walking (render_window op=play first)' };
        const w = play.walker, before = fromSite(w.feet());
        if (turn) w.yaw += (turn * Math.PI) / 180;
        const input = {};
        for (const k of keys || []) input[k] = true;
        const n = Math.round(Math.max(0, Math.min(seconds || 0, 120)) * 60);
        for (let i = 0; i < n; ++i) { w.step(1 / 60, input, -200); play.elapsed += 1 / 60; }
        walkerToCamera(0);
        return Object.assign(playState(), { before });
    },
    physicsStart() { noPhysics(); }, physicsEnd() { return true; }, physicsRun() { noPhysics(); }, physicsSet() { noPhysics(); },
    physicsState() { return { on: false }; }, physicsTool() { noPhysics(); }, physicsCentre() { noPhysics(); }, physicsMoved() { return true; },
    showGo(s) { if (!built) throw new Error('The environment is not built yet.'); return showGo(s); },
    showLayers(list) { return setStopLayers(list); },
    showMaterials(list) { return setStopMaterials(list); },
    showEnd() { endShow(); setStopLayers([]); setStopMaterials([]); return true; },
    showState() { return showState(); },
};

if (!navigator.gpu) {
    note('error', noGpu);
}
post({ type: 'ready' });
