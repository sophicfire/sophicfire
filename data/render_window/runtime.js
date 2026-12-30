// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER (docs/commands/render_window.md): the render window's page. three.js runs in the system web view;
// Sophicfire (src/RenderWindow.cpp; RenderWebViewMac.mm, RenderWebViewWin.cpp) talks to it through window.sfHost and
// messages back: on the Mac WebKit's "sf" handler (window.webkit.messageHandlers.sf), on Windows WebView2's
// window.chrome.webview. Everything is fetched from the app itself (sophicfire-render://sf/ on the Mac,
// https://sophicfire-render.invalid/ on Windows, never the network):
//   /app/three/...           three.js 0.187.0 (third_party/three, unmodified)
//   /app/render_window/...   this page, this file, the built-in scenes (data/render_window)
//   /live/state.json         the objects to show: id, file, version (the window's LiveExport, glTF mode)
//   /live/objects/obj_N.glb  one object each, metres, Y up, at its place
//   /scene/current.js        the scene code (an ES module whose default export is setup(sf))
//   /user/<name>.<ext>       one of the user's own images (card THREE-TEX): <name> is the path as written (base64url),
//                            served only when a material's user text or the scene code names it
//
// This file does what every scene needs: the renderer (ACES, sRGB, shadows), the model loaded and merged, the camera
// following the viewport, OrbitControls, time, errors, pictures, frame-by-frame rendering. A scene does the rest:
// environment, lights, materials, animation.
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { HDRLoader } from 'three/addons/loaders/HDRLoader.js';
import { EXRLoader } from 'three/addons/loaders/EXRLoader.js';
import { autoChoice, autoMaterial, describeMatch, describeMaterial, matcherOf, ownColours, preset, presets, ruleMaterial, splitPanes } from './materials.js';
import { surfaceUv } from './surface_uv.js';
import { Octree } from 'three/addons/math/Octree.js';
import { Capsule } from 'three/addons/math/Capsule.js';
import { createWalker } from './walk.js';
import { createStopPlayer, sunOn } from './show.js';
import { createPhysics, materialFor as physMaterial } from './physics.js';

// ---------------------------------------------------------------- talking to Sophicfire
const post = (m) => {
    try {
        const t = JSON.stringify(m);
        if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.sf) window.webkit.messageHandlers.sf.postMessage(t);
        else if (window.chrome && window.chrome.webview) window.chrome.webview.postMessage(t);
    } catch (e) { /* not in Sophicfire */ }
};

// Errors and the console, with where they come from (the scene's line numbers are its own file's).
const log = [];
let lastError = null;
let sceneError = null;
function shortSource(src) {
    if (!src) return '';
    const s = String(src).replace(/^[a-z][a-z0-9+.-]*:\/\/[^/]*/i, '').replace(/\?.*$/, '');  // the app's own address taken off
    return s.startsWith('/scene/') ? 'scene' : s;
}
function note(level, text, source, line, column) {
    const e = { level, text: String(text), source: shortSource(source), line: line || 0, column: column || 0, time: Date.now() };
    log.push(e);
    if (log.length > 200) log.shift();
    if (level === 'error') lastError = e;
    post({ type: 'log', entry: e });
    return e;
}
// Where an Error was thrown: WebKit gives line and sourceURL; otherwise the first line of its stack that names a file.
function whereOf(err) {
    let source = err && err.sourceURL, line = err && err.line, column = err && err.column;
    const stack = err && err.stack ? String(err.stack) : '';
    const scene = stack.split('\n').find((l) => l.includes('/scene/')) || stack.split('\n').find((l) => /:\d+:\d+/.test(l));
    if (scene) {
        const m = scene.match(/([a-z][a-z0-9+.-]*:\/\/[^\s)]*?):(\d+):(\d+)/);
        if (m) { source = m[1]; line = +m[2]; column = +m[3]; }
    }
    return { source, line, column };
}
window.addEventListener('error', (ev) => {
    note('error', ev.message || (ev.error && ev.error.message) || 'error', ev.filename, ev.lineno, ev.colno);
});
window.addEventListener('unhandledrejection', (ev) => {
    const r = ev.reason;
    const w = whereOf(r);
    note('error', (r && r.message) ? `${r.name || 'Error'}: ${r.message}` : String(r), w.source, w.line, w.column);
});
for (const level of ['error', 'warn']) {
    const original = console[level].bind(console);
    console[level] = (...args) => {
        original(...args);
        const err = args.find((a) => a instanceof Error);
        const w = err ? whereOf(err) : whereOf(new Error());
        note(level === 'warn' ? 'warning' : 'error', args.map((a) => (a instanceof Error ? a.message : typeof a === 'string' ? a : (() => { try { return JSON.stringify(a); } catch (e) { return String(a); } })())).join(' '), w.source, w.line, w.column);
    };
}

// ---------------------------------------------------------------- renderer, scene, cameras
// Card WEBGPU: a scene that says export const renderer = 'webgpu' is drawn by three.js's WebGPURenderer; the host then
// loads this page as page.html?renderer=webgpu. Without WebGPU on the system it draws through WebGL 2 instead.
const PAGE_RENDERER = new URLSearchParams(location.search).get('renderer') === 'webgpu' ? 'webgpu' : 'webgl';
const renderer = PAGE_RENDERER === 'webgpu'
    ? new (await import('three/webgpu')).WebGPURenderer({ antialias: true, powerPreference: 'high-performance',
                                                          forceWebGL: new URLSearchParams(location.search).has('webgl2') })  // tests: as without WebGPU
    : new THREE.WebGLRenderer({ antialias: true, powerPreference: 'high-performance' });
if (PAGE_RENDERER === 'webgpu') await renderer.init();
// Draw calls in the last frame (WebGPURenderer's render.calls counts from the start; its drawCalls is the frame's).
const drawCallsNow = () => (PAGE_RENDERER === 'webgpu' ? renderer.info.render.drawCalls : renderer.info.render.calls);
// What draws: 'webgl', 'webgpu', or 'webgl2' (a WebGPU scene where the system has no WebGPU).
const BACKEND = PAGE_RENDERER === 'webgl' ? 'webgl' : renderer.backend && renderer.backend.isWebGPUBackend ? 'webgpu' : 'webgl2';
renderer.setPixelRatio(window.devicePixelRatio);
renderer.setSize(window.innerWidth, window.innerHeight);
renderer.outputColorSpace = THREE.SRGBColorSpace;
renderer.toneMapping = THREE.ACESFilmicToneMapping;
renderer.toneMappingExposure = 1.0;
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFShadowMap;
document.body.appendChild(renderer.domElement);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(40, window.innerWidth / window.innerHeight, 0.1, 10000);
const ortho = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10000);
let follow = true;                 // the camera follows the viewport (set by the window's Follow viewport)
let parallel = false;              // the viewport is a parallel view: drawn with `ortho`
let orthoHeight = 10;              // metres the parallel view shows from bottom to top
camera.position.set(12, 9, 14);
const target = new THREE.Vector3();
const model = new THREE.Group();   // the model: merged meshes, metres, Y up
model.name = 'Sophicfire model';
scene.add(model);
const pivot = new THREE.Group();   // sf.spin turns the model about its middle
const bounds = new THREE.Box3(new THREE.Vector3(-1, 0, -1), new THREE.Vector3(1, 2, 1));
const sun = new THREE.Vector3(-0.45, 0.75, 0.48).normalize();
const views = [];

const controls = new OrbitControls(camera, renderer.domElement);
controls.enableDamping = false;
// The mouse as in Sophicfire's viewports: right-drag (or left-drag: nothing is picked here) turns the view about the
// vertical, Shift + drag and the middle button pan, the wheel or two fingers zoom towards the cursor.
controls.mouseButtons = { LEFT: THREE.MOUSE.ROTATE, MIDDLE: THREE.MOUSE.PAN, RIGHT: THREE.MOUSE.ROTATE };
controls.zoomToCursor = true;
controls.screenSpacePanning = true;
controls.rotateSpeed = 0.8;
renderer.domElement.addEventListener('contextmenu', (e) => e.preventDefault());
// The middle button pans: never the browser's own middle-button scrolling (Windows).
renderer.domElement.addEventListener('mousedown', (e) => { if (e.button === 1) e.preventDefault(); });
// A parallel view zooms by what it shows, kept in step with the distance OrbitControls changes.
let orthoPerMetre = 0;
// A drag in the window: the camera is the user's now; the viewport no longer moves it (the window unticks Follow).
controls.addEventListener('start', () => { if (follow) { follow = false; post({ type: 'user_camera' }); } });
controls.addEventListener('change', () => {
    if (!parallel) return;
    if (orthoPerMetre > 0) {
        orthoHeight = orthoPerMetre * camera.position.distanceTo(controls.target);
        setAspect(framing ? framing.w : window.innerWidth, framing ? framing.h : window.innerHeight);
    }
    syncOrthoFromPerspective();
});

function activeCamera() { return parallel ? ortho : camera; }

function syncOrthoFromPerspective() {
    ortho.position.copy(camera.position);
    ortho.quaternion.copy(camera.quaternion);
    ortho.up.copy(camera.up);
}

// Near and far planes from the model's size and the eye's distance to it, so a 2 m chair and a 1 km bridge both look right.
function fitClipping() {
    const cam = activeCamera();
    const sphere = bounds.getBoundingSphere(new THREE.Sphere());
    const r = Math.max(sphere.radius, 0.5);
    const d = cam.position.distanceTo(sphere.center);
    const far = Math.max((d + r) * 30, 3000);
    const near = Math.max(0.01, Math.min(Math.max(d - r, 0.05) * 0.25, r * 0.02));
    for (const c of [camera, ortho]) { c.near = near; c.far = far; }
    camera.updateProjectionMatrix();
    ortho.updateProjectionMatrix();
    return far;
}

function setAspect(w, h) {
    camera.aspect = w / h;
    const half = orthoHeight / 2;
    ortho.left = -half * w / h; ortho.right = half * w / h; ortho.top = half; ortho.bottom = -half;
    camera.updateProjectionMatrix();
    ortho.updateProjectionMatrix();
}

window.addEventListener('resize', () => {
    if (framing) return;
    renderer.setSize(window.innerWidth, window.innerHeight);
    setAspect(window.innerWidth, window.innerHeight);
});
setAspect(window.innerWidth, window.innerHeight);

// ---------------------------------------------------------------- the model: our own small glTF reader and merging
// Sophicfire's .glb files are simple (core/SceneExport.cpp): node matrices (or TRS), triangles with POSITION, NORMAL and
// indices, basic PBR materials. Reading them here takes a fraction of GLTFLoader's time, which counts at 7000 objects.
function readGlb(buffer) {
    const dv = new DataView(buffer);
    if (dv.getUint32(0, true) !== 0x46546c67) throw new Error('not a glb file');
    let offset = 12, json = null, bin = null;
    while (offset < buffer.byteLength) {
        const len = dv.getUint32(offset, true), kind = dv.getUint32(offset + 4, true);
        if (kind === 0x4e4f534a) json = JSON.parse(new TextDecoder().decode(new Uint8Array(buffer, offset + 8, len)));
        else if (kind === 0x004e4942) bin = new Uint8Array(buffer, offset + 8, len);
        offset += 8 + len;
    }
    if (!json) throw new Error('glb without JSON');
    const accessor = (i, wantFloat) => {
        const a = json.accessors[i];
        const v = json.bufferViews[a.bufferView];
        const start = bin.byteOffset + (v.byteOffset || 0) + (a.byteOffset || 0);
        const n = a.count * ({ SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4 }[a.type] || 1);
        const stride = v.byteStride || 0;
        const T = { 5126: Float32Array, 5125: Uint32Array, 5123: Uint16Array, 5121: Uint8Array }[a.componentType];
        const comps = n / a.count;
        if (!stride || stride === comps * T.BYTES_PER_ELEMENT) {
            const raw = (start % T.BYTES_PER_ELEMENT === 0) ? new T(bin.buffer, start, n) : new T(bin.buffer.slice(start, start + n * T.BYTES_PER_ELEMENT));
            return wantFloat ? new Float32Array(raw) : Uint32Array.from(raw);
        }
        const out = wantFloat ? new Float32Array(n) : new Uint32Array(n);
        const view = new DataView(bin.buffer);
        for (let k = 0; k < a.count; ++k)
            for (let c = 0; c < comps; ++c) out[k * comps + c] = view.getFloat32(start + k * stride + c * 4, true);
        return out;
    };
    const parts = [];
    const visit = (ni, parent, inherited) => {
        const n = json.nodes[ni];
        // What the object's node says (card THREE-MAT): layer, name, user text, building kind; members inherit it.
        const extras = n.extras ? Object.assign({}, inherited, n.extras) : inherited;
        const m = new THREE.Matrix4();
        if (n.matrix) m.fromArray(n.matrix);
        else if (n.translation || n.rotation || n.scale) {
            m.compose(new THREE.Vector3().fromArray(n.translation || [0, 0, 0]), new THREE.Quaternion().fromArray(n.rotation || [0, 0, 0, 1]),
                      new THREE.Vector3().fromArray(n.scale || [1, 1, 1]));
        }
        const world = parent.clone().multiply(m);
        if (n.mesh !== undefined) {
            for (const p of json.meshes[n.mesh].primitives) {
                if (p.mode !== undefined && p.mode !== 4) continue;
                if (p.attributes.POSITION === undefined) continue;
                const pos = accessor(p.attributes.POSITION, true).slice();
                const nor = p.attributes.NORMAL !== undefined ? accessor(p.attributes.NORMAL, true).slice() : null;
                let idx = p.indices !== undefined ? accessor(p.indices, false) : null;
                if (!idx) { idx = new Uint32Array(pos.length / 3); for (let k = 0; k < idx.length; ++k) idx[k] = k; }
                const geo = new THREE.BufferGeometry();
                geo.setAttribute('position', new THREE.BufferAttribute(pos, 3));
                if (nor) geo.setAttribute('normal', new THREE.BufferAttribute(nor, 3));
                geo.applyMatrix4(world);
                if (!nor) geo.setIndex(new THREE.BufferAttribute(idx, 1)), geo.computeVertexNormals(), geo.setIndex(null);
                const part = { material: materialKey(json.materials && json.materials[p.material]), position: geo.attributes.position.array,
                               normal: geo.attributes.normal.array, index: idx, extras };
                // Card UVMAT, batch 3: a mesh that came in with texture coordinates of its own (the file says so): kept,
                // and used for the object's images instead of the coordinates in metres made here. glTF's v runs down.
                const meshExtras = json.meshes[n.mesh].extras;
                if (meshExtras && meshExtras.own_uv && p.attributes.TEXCOORD_0 !== undefined) {
                    const uv = accessor(p.attributes.TEXCOORD_0, true).slice();
                    for (let k = 1; k < uv.length; k += 2) uv[k] = 1 - uv[k];
                    if (uv.length / 2 === part.position.length / 3) part.uv = uv;
                }
                const kind = extras.arch_kind;
                const split = (kind === 'window' || kind === 'curtain_wall' || kind === 'door') ? splitPanes(part.position, idx) : null;
                if (split) {
                    parts.push(Object.assign({}, part, { index: split[0], pane: true }));
                    if (split[1].length) parts.push(Object.assign({}, part, { index: split[1] }));
                } else parts.push(part);
            }
        }
        for (const k of n.children || []) visit(k, world, extras);
    };
    const sc = json.scenes ? json.scenes[json.scene || 0] : { nodes: json.nodes.map((_, i) => i) };
    for (const ni of sc.nodes) visit(ni, new THREE.Matrix4(), {});
    return parts;
}

// Materials by what they look like: objects of the same colour and finish share one material and are merged together.
const materialDefs = new Map();  // key -> {color, metalness, roughness, opacity}
function materialKey(m) {
    const pbr = (m && m.pbrMetallicRoughness) || {};
    let c = pbr.baseColorFactor || [0.6, 0.6, 0.6, 1];
    // Black is the Default layer's colour, not a choice of material: such objects show a light neutral grey.
    if (c[0] === 0 && c[1] === 0 && c[2] === 0) c = [0.6, 0.6, 0.6, c[3] === undefined ? 1 : c[3]];
    const d = { color: [c[0], c[1], c[2]], opacity: c[3] === undefined ? 1 : c[3],
                metalness: pbr.metallicFactor === undefined ? 0 : pbr.metallicFactor,
                roughness: pbr.roughnessFactor === undefined ? 0.6 : pbr.roughnessFactor };
    const key = [...d.color.map((v) => v.toFixed(4)), d.opacity.toFixed(3), d.metalness.toFixed(3), d.roughness.toFixed(3)].join('/');
    if (!materialDefs.has(key)) materialDefs.set(key, d);
    return key;
}
const materials = new Map();  // key -> the material the merged meshes use (made again when a scene is loaded)
function materialFor(key) {
    let m = materials.get(key);
    if (m) return m;
    if (key.startsWith('o:')) return overrides[Number(key.slice(2))].material;
    if (key.startsWith('so:')) { const o = stopOverrides.find((x) => 'so:' + x.key === key); if (o) return o.material; }
    if (key.startsWith('p:')) {
        m = panelMaterialOf(groupInfo.get(key).info);
        materials.set(key, m);
        return m;
    }
    if (key.startsWith('a:')) {
        const g = groupInfo.get(key);
        m = autoMaterial(g.choice, g.info);
        materials.set(key, m);
        return m;
    }
    const d = materialDefs.get(key);
    m = new THREE.MeshStandardMaterial({ color: new THREE.Color().setRGB(d.color[0], d.color[1], d.color[2], THREE.LinearSRGBColorSpace),
                                         metalness: d.metalness, roughness: d.roughness, side: THREE.DoubleSide,
                                         transparent: d.opacity < 1, opacity: d.opacity, depthWrite: d.opacity >= 1 });
    m.shadowSide = THREE.FrontSide;  // no shadow acne on two-sided surfaces
    m.name = key;
    materials.set(key, m);
    return m;
}

// Card THREE-MAT2: a material given in the Materials panel (or by op=material with a preset's name): the object's user
// text material.Name (a preset) with its colour, material.Roughness, .Metallic and .Opacity as the panel wrote them.
function userKey(info, field) {
    const want = ['material.' + field, 'dnurbs.material.' + field];
    for (const [k, v] of Object.entries(info.userText || {})) if (want.includes(k.toLowerCase())) return String(v);
    return null;
}
function panelChoice(info) {
    let name = userKey(info, 'name');
    // Card THREE-TEX: images in the user text (material.Map, .NormalMap, .RoughnessMap, .AoMap, .TileSize "w,h",
    // .TileRotation degrees, .TileOffset "x,y"); with no ready material named, plaster under them.
    const tex = {};
    for (const [field, kind] of [['map', 'map'], ['normalmap', 'normalMap'], ['roughnessmap', 'roughnessMap'], ['aomap', 'aoMap']]) {
        const v = userKey(info, field);
        if (v && v.trim()) tex[kind] = v.trim();
    }
    const hasTex = Object.keys(tex).length > 0;
    if ((!name || !presets[name.trim().toLowerCase()]) && hasTex) name = 'plaster';
    if (!name || !presets[name.trim().toLowerCase()]) return null;
    const num = (f, d) => { const v = parseFloat(userKey(info, f)); return Number.isFinite(v) ? Math.min(1, Math.max(0, v)) : d; };
    const c = { name: name.trim().toLowerCase(), hex: info.hex, roughness: num('roughness', null), metallic: num('metallic', null), opacity: num('opacity', 1) };
    if (hasTex) {
        const pair = (f) => (userKey(info, f) || '').split(/[ ,;x×]+/).map(Number).filter(Number.isFinite);
        const tile = pair('tilesize');
        c.tex = Object.assign(tex, { tile: tile.length ? tile : [1, 1], rotation: parseFloat(userKey(info, 'tilerotation')) || 0, offset: pair('tileoffset') });
        // Batch 3: the mesh's own coordinates say where the image lies: no tile size, turn or shift (as an export).
        if (info.ownUv) Object.assign(c.tex, { tile: [1, 1], rotation: 0, offset: [], own: true });
        // The colour image's alpha cuts holes (material.Cutout: leaves, fences, perforated sheets that came in with a file).
        const cut = (userKey(info, 'cutout') || '').trim().toLowerCase();
        if (tex.map && cut && cut !== '0' && cut !== 'no' && cut !== 'false') c.tex.cutout = true;
    }
    c.key = `p:${c.name}:${c.hex}:${c.roughness}:${c.metallic}:${c.opacity}` + (c.tex ? ':' + JSON.stringify(c.tex) : '');
    return c;
}
function panelMaterialOf(info) {
    const c = panelChoice(info);
    const m = preset(c.name);
    let col = new THREE.Color().setRGB(info.color[0], info.color[1], info.color[2], THREE.LinearSRGBColorSpace);
    // A picture with colours of its own (rust, terrazzo ...) under the colour the panel gave with it: shown as it is.
    if (ownColours[c.name] && !c.tex && String(c.hex || '').toLowerCase() === ownColours[c.name]) col = new THREE.Color(1, 1, 1);
    if (!m.emissive || m.emissive.getHex() === 0) m.color.copy(col);
    if (m.transmission > 0 && m.attenuationColor) m.attenuationColor.copy(col);
    // A roughness map multiplies: brushed steel (map, 1 in the page) is 0.4 in the panel.
    if (c.roughness !== null) m.roughness = m.roughnessMap ? Math.min(1, c.roughness * 2.5) : c.roughness;
    if (c.metallic !== null) m.metalness = c.metallic;
    if (!(m.transmission > 0) && c.opacity < 0.99) { m.transparent = true; m.opacity = c.opacity; m.depthWrite = false; }
    if (c.tex) {
        // The user's image replaces the page's drawn texture; the panel's colour tints it (white: as the image is).
        for (const k of ['map', 'normalMap', 'roughnessMap', 'bumpMap']) if (c.tex[k] || c.tex.map) m[k] = null;
        if (m.roughnessMap === null && c.roughness !== null) m.roughness = c.roughness;
        // Under a colour image the object is white; were the file missing, the ready material's own colour shows.
        const fallbackColor = c.hex === 'ffffff' || c.hex === '#ffffff' ? preset(c.name).color.clone() : m.color.clone();
        texturize(m, Object.assign({ tint: true, fallbackColor }, c.tex));
        if (c.tex.own) m.userData.ownUv = true;
        if (c.tex.cutout) { m.alphaTest = 0.5; m.transparent = false; m.depthWrite = true; }
    }
    m.side = THREE.DoubleSide;
    m.name = c.name;
    return m;
}

// ---------------------------------------------------------------- the user's own images (card THREE-TEX)
// Textures and environment images come from the user's own files, through /user/ (the app serves only files a
// material's user text or the scene code names; a relative path is the 3dm's folder's). A file that cannot be read is
// noted (op=materials, status) and the material keeps its colour.
const b64url = (text) => btoa(String.fromCharCode(...new TextEncoder().encode(text))).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
function userUrl(path) {
    path = String(path).trim();
    if (/^(\/user\/|blob:|data:|https?:)/.test(path)) return path;
    const ext = (path.match(/\.([A-Za-z0-9]+)$/) || ['', 'bin'])[1].toLowerCase();
    return `/user/${b64url(path)}.${ext}`;
}
const texLoader = new THREE.TextureLoader();
const imageCache = new Map();    // path -> {state: 'loading' | 'ok' | 'missing', texture, users: [textures waiting]}
const missingImages = new Set(); // paths that could not be read
let imagesPending = 0;
// A texture of the image at `path` (a fresh THREE.Texture sharing the image): colour images in sRGB, data maps linear.
// `onMissing` runs if the file cannot be read.
function imageTexture(path, colour, onMissing) {
    let e = imageCache.get(path);
    if (!e) {
        e = { state: 'loading', texture: null, users: [], misses: [] };
        imageCache.set(path, e);
        ++imagesPending;
        e.texture = texLoader.load(userUrl(path), () => {
            e.state = 'ok'; --imagesPending;
            for (const t of e.users) { t.image = e.texture.image; t.needsUpdate = true; }
            e.users.length = 0; e.misses.length = 0;
        }, undefined, () => {
            e.state = 'missing'; --imagesPending;
            missingImages.add(path);
            note('warn', `image not found or not readable: ${path} (the material keeps its colour)`);
            for (const f of e.misses) f();
            e.users.length = 0; e.misses.length = 0;
        });
    }
    if (e.state === 'missing') { if (onMissing) onMissing(); return null; }
    const t = new THREE.Texture();
    t.colorSpace = colour ? THREE.SRGBColorSpace : THREE.NoColorSpace;
    t.wrapS = t.wrapT = THREE.RepeatWrapping;
    t.anisotropy = Math.min(8, renderer.capabilities.getMaxAnisotropy());
    if (e.state === 'ok') { t.image = e.texture.image; t.needsUpdate = true; } else { e.users.push(t); if (onMissing) e.misses.push(onMissing); }
    return t;
}
// The texture's size on the surface: one image covers tile = [w, h] metres, turned `rotation` degrees, moved by `offset`
// metres. The page's coordinates are metres (surface_uv.js), so repeat is 1 / tile.
function placeTexture(t, o) {
    const tile = Array.isArray(o.tile) ? o.tile : (o.tile ? [o.tile, o.tile] : [1, 1]);
    const w = Math.max(1e-4, Number(tile[0]) || 1), h = Math.max(1e-4, Number(tile[1] === undefined ? tile[0] : tile[1]) || 1);
    t.repeat.set(1 / w, 1 / h);
    t.rotation = ((Number(o.rotation) || 0) * Math.PI) / 180;
    const off = Array.isArray(o.offset) ? o.offset : [0, 0];
    t.offset.set((Number(off[0]) || 0) / w, (Number(off[1]) || 0) / h);
    return t;
}
const MAP_KINDS = { map: true, normalMap: false, roughnessMap: false, aoMap: false };
// Gives material `m` the images in `o` ({map, normalMap, roughnessMap, aoMap, tile, rotation, offset}); a colour map
// makes the colour white (the image is the colour) unless o.tint is true.
function texturize(m, o) {
    let any = false;
    for (const [kind, colour] of Object.entries(MAP_KINDS)) {
        if (!o[kind]) continue;
        const v = o[kind];
        // A file that is not there: no image, and the colour it would have had (o.fallbackColor) instead of the white under it.
        const t = v && v.isTexture ? v : imageTexture(String(v), colour, () => {
            m[kind] = null;
            if (kind === 'map' && o.fallbackColor) m.color.copy(o.fallbackColor);
            m.needsUpdate = true;
        });
        if (!t) continue;
        if (!(v && v.isTexture)) placeTexture(t, o);
        m[kind] = t;
        any = true;
        if (kind === 'map' && !o.tint) m.color.set(0xffffff);
        if (kind === 'normalMap' && o.normalScale !== undefined) m.normalScale.set(o.normalScale, o.normalScale);
    }
    if (any) m.needsUpdate = true;
    return m;
}
// sf.material(match, {...}): a plain object instead of a material. {preset: 'brick'} (or a colour, roughness,
// metalness) and the images: {map: 'bricks.png', normalMap, roughnessMap, aoMap, tile: [0.24, 0.12], rotation, offset}.
function materialFromSpec(o) {
    const m = o.preset ? preset(o.preset) : new THREE.MeshStandardMaterial({ roughness: 0.8 });
    if (o.preset) for (const k of ['map', 'normalMap', 'roughnessMap', 'bumpMap']) if (o[k] || o.map) m[k] = null;  // the image replaces the drawn one
    if (o.color !== undefined) m.color.set(o.color);
    if (o.roughness !== undefined) m.roughness = o.roughness;
    if (o.metalness !== undefined) m.metalness = o.metalness;
    m.name = o.name || (o.map ? 'textured ' + String(o.map).split(/[\\/]/).pop() : m.name);
    return texturize(m, o);
}

// ---------------------------------------------------------------- which material each part gets (card THREE-MAT)
// In order: the scene's sf.material overrides (the last one that matches), the Materials panel's (THREE-MAT2: user
// text material.Name), the automatic choice (materials.js:
// building kind, words in the name or layer, the object's opacity or metallic) unless sf.autoMaterials is false, the
// object's colour. Parts with the same choice are merged together.
const overrides = [];          // {test, material, match}
let stopOverrides = [];        // card THREE-SHOW: {test, material, match, name, key} of the stop shown
let autoMaterials = true;
const groupInfo = new Map();   // group key -> {rule, why, choice, info}
const DROP = new Set(['sophicfire_id', 'uuid', 'layer', 'tags', 'url', 'arch_kind', 'face_names', 'block', 'cloner']);
const toSrgb = (x) => Math.round(255 * (x <= 0.0031308 ? 12.92 * x : 1.055 * Math.pow(x, 1 / 2.4) - 0.055));
function partInfo(id, name, part) {
    const e = part.extras || {}, d = materialDefs.get(part.material);
    const userText = {};
    for (const [k, v] of Object.entries(e)) if (!DROP.has(k) && !k.startsWith('arch_')) userText[k] = v;
    const rgb255 = d.color.map(toSrgb);
    return { id, name: name || '', layer: e.layer || '', userText, archKind: e.arch_kind || '', pane: !!part.pane,
             ownUv: !!part.uv, color: d.color, rgb255, hex: '#' + rgb255.map((v) => v.toString(16).padStart(2, '0')).join(''),
             opacity: d.opacity, metallic: d.metalness, roughness: d.roughness };
}
function groupOf(part) {
    // Card THREE-SHOW: a stop's ready materials come first, while it is shown.
    for (let i = stopOverrides.length - 1; i >= 0; --i) {
        let hit = false;
        try { hit = !!stopOverrides[i].test(part.info); } catch (e) { /* matches nothing */ }
        if (hit) {
            const key = 'so:' + stopOverrides[i].key;
            if (!groupInfo.has(key)) groupInfo.set(key, { rule: 'show', why: `the presentation's stop: ${stopOverrides[i].match} as ${stopOverrides[i].name}` });
            return key;
        }
    }
    for (let i = overrides.length - 1; i >= 0; --i) {
        let hit = false;
        try { hit = !!overrides[i].test(part.info); } catch (e) { /* a match function that throws matches nothing */ }
        if (hit) {
            const key = 'o:' + i;
            if (!groupInfo.has(key)) groupInfo.set(key, { rule: 'override', why: `sf.material(${overrides[i].match}) #${i + 1}` });
            return key;
        }
    }
    const pc = panelChoice(part.info);
    if (pc) {
        if (!groupInfo.has(pc.key)) groupInfo.set(pc.key, { rule: 'panel', why: `material.Name = ${pc.name} (Materials panel)`, info: part.info });
        return pc.key;
    }
    if (autoMaterials) {
        if (part.auto === undefined) part.auto = autoChoice(part.info);
        if (part.auto) {
            if (!groupInfo.has(part.auto.key)) groupInfo.set(part.auto.key, { rule: part.auto.rule, why: part.auto.why, choice: part.auto, info: part.info });
            return part.auto.key;
        }
    }
    if (!groupInfo.has(part.material)) groupInfo.set(part.material, { rule: 'colour', why: 'its colour' });
    return part.material;
}
// After a scene's setup (overrides and sf.autoMaterials known): every part into its group again; only when something
// moved are the chunks made again.
function regroupAll() {
    let moved = false;
    for (const o of objects.values()) for (const p of o.parts || []) if (groupOf(p) !== p.group) { moved = true; break; }
    if (!moved) return false;
    for (const c of chunks) if (c.mesh) { model.remove(c.mesh); c.mesh.geometry.dispose(); }
    chunks.length = 0;
    totalTriangles = 0;
    for (const [id, o] of objects) { o.chunks.clear(); addObjectParts(id, o.parts || [], []); }
    rebuildChunks();
    return true;
}
// A material asking for its surface cells (sf.surfaceCells: the Night scene's lit windows) gets, per vertex, attribute
// sfCell = (the object's own number 0..1, height above the part's foot in metres, the part's height, the distance along
// its surface in metres): a shader can split each glass object into storeys and bays that follow the building.
const wantsCells = (m) => !!(m && m.userData && m.userData.sfCells);
let cellsPending = false;
function objectSeed(id) {
    let h = 2166136261;
    const t = String(id);
    for (let i = 0; i < t.length; ++i) { h ^= t.charCodeAt(i); h = Math.imul(h, 16777619); }
    return ((h >>> 0) % 100003) / 100003;
}
const needsUv = (m) => !!(m.map || m.roughnessMap || m.normalMap || m.bumpMap || m.metalnessMap || m.aoMap || m.alphaMap || m.anisotropy);
// Glass (anything light goes through) casts no depth shadow: the glass shadow pass below tints the sun's light instead.
const isGlassy = (m) => !!m && (m.transmission > 0 || (m.transparent && m.opacity < 1));
const castsShadow = (m) => !isGlassy(m);

// Merging: an object's triangles go into a chunk of its material (up to CHUNK_TRIANGLES each). A change to an object
// makes only its chunks again. Thousands of objects become a few dozen draw calls.
const CHUNK_TRIANGLES = 400000;
const objects = new Map();  // id -> {file, version, parts, chunks:Set, triangles}
const chunks = [];          // {key, members:Map(id -> parts), triangles, mesh, dirty}
let totalTriangles = 0;
function chunkFor(key, triangles, prefer) {
    for (const c of prefer) if (c.key === key && c.triangles + triangles <= CHUNK_TRIANGLES) return c;
    for (const c of chunks) if (c.key === key && c.triangles + triangles <= CHUNK_TRIANGLES) return c;
    const c = { key, members: new Map(), triangles: 0, mesh: null, dirty: true };
    chunks.push(c);
    return c;
}
function removeObjectParts(id) {
    const o = objects.get(id);
    if (!o) return [];
    const was = [...o.chunks];
    for (const c of o.chunks) {
        const parts = c.members.get(id) || [];
        for (const p of parts) c.triangles -= p.index.length / 3;
        c.members.delete(id);
        c.dirty = true;
    }
    totalTriangles -= o.triangles;
    o.chunks.clear();
    return was;
}
function addObjectParts(id, parts, prefer) {
    const o = objects.get(id);
    o.triangles = 0;
    for (const p of parts) {
        const t = p.index.length / 3;
        p.group = groupOf(p);
        const c = chunkFor(p.group, t, prefer);
        if (!c.members.has(id)) c.members.set(id, []);
        c.members.get(id).push(p);
        c.triangles += t;
        c.dirty = true;
        o.chunks.add(c);
        o.triangles += t;
    }
    totalTriangles += o.triangles;
}
// Card THREE-SHOW: layers a presentation's stop turns off (its layer state), hidden here only (the document's layers
// stay as they are): full names, a layer's sublayers with it.
let hiddenLayers = new Set();
let physOwned = new Set();   // card THREE-PHYS: ids drawn as bodies
function shownPart(p) {
    // card THREE-PHYS: an object that is a moving body is drawn by its own mesh, not in the merged ones
    if (physOwned.size && p.info && physOwned.has(p.info.id)) return false;
    if (!hiddenLayers.size) return true;
    const l = (p.info && p.info.layer) || '';
    for (const h of hiddenLayers) if (l === h || l.startsWith(h + '::')) return false;
    return true;
}
function rebuildChunks() {
    let changed = false;
    for (let i = chunks.length - 1; i >= 0; --i) {
        const c = chunks[i];
        if (!c.dirty) continue;
        c.dirty = false;
        changed = true;
        if (c.mesh) { model.remove(c.mesh); c.mesh.geometry.dispose(); c.mesh = null; }
        if (!c.members.size) { chunks.splice(i, 1); continue; }
        const mat = materialFor(c.key);
        // Card THREE-TEX: a textured material gets each part's coordinates in metres along its surface (surface_uv.js,
        // made once a part and kept).
        const cells = wantsCells(mat);
        const withUv = needsUv(mat) || cells;
        const own = !!(mat.userData && mat.userData.ownUv);   // batch 3: the parts' own coordinates
        const src = (p) => (withUv ? (own && p.uv ? p : (p.unrolled || (p.unrolled = surfaceUv(p.position, p.normal, p.index)))) : p);
        let nv = 0, ni = 0;
        for (const parts of c.members.values()) for (const p of parts) { if (!shownPart(p)) continue; const q = src(p); nv += q.position.length; ni += q.index.length; }
        const pos = new Float32Array(nv), nor = new Float32Array(nv), uv = withUv ? new Float32Array((nv / 3) * 2) : null;
        const idx = (nv / 3 > 65535) ? new Uint32Array(ni) : new Uint16Array(ni);
        const cell = cells ? new Float32Array((nv / 3) * 4) : null;
        let ov = 0, oi = 0;
        for (const [id, parts] of c.members)
            for (const p of parts) {
                if (!shownPart(p)) continue;
                const q = src(p);
                pos.set(q.position, ov); nor.set(q.normal, ov);
                if (cell) {
                    let y0 = Infinity, y1 = -Infinity;
                    for (let k = 1; k < q.position.length; k += 3) { y0 = Math.min(y0, q.position[k]); y1 = Math.max(y1, q.position[k]); }
                    const seed = objectSeed(id);
                    for (let k = 0, n = q.position.length / 3; k < n; ++k) {
                        const o = (ov / 3 + k) * 4;
                        cell[o] = seed; cell[o + 1] = q.position[3 * k + 1] - y0; cell[o + 2] = y1 - y0; cell[o + 3] = q.uv[2 * k];
                    }
                }
                if (uv) uv.set(q.uv, (ov / 3) * 2);
                const base = ov / 3;
                for (let k = 0; k < q.index.length; ++k) idx[oi + k] = q.index[k] + base;
                ov += q.position.length; oi += q.index.length;
            }
        const g = new THREE.BufferGeometry();
        g.setAttribute('position', new THREE.BufferAttribute(pos, 3));
        g.setAttribute('normal', new THREE.BufferAttribute(nor, 3));
        g.setIndex(new THREE.BufferAttribute(idx, 1));
        if (uv) g.setAttribute('uv', new THREE.BufferAttribute(uv, 2));
        if (cell) g.setAttribute('sfCell', new THREE.BufferAttribute(cell, 4));
        g.computeBoundingBox();
        g.computeBoundingSphere();
        const mesh = new THREE.Mesh(g, mat);
        mesh.castShadow = castsShadow(mat);
        mesh.receiveShadow = true;
        mesh.name = 'merged ' + c.key;
        c.mesh = mesh;
        model.add(mesh);
    }
    if (changed) { modelChanged(); if (play && play.walker) play.dirtySince = performance.now(); }
    return changed;
}

function modelChanged() {
    const box = new THREE.Box3();
    const keepRotation = model.rotation.y, keepPosition = model.position.clone();
    model.rotation.y = 0; model.position.set(0, 0, 0); model.updateMatrixWorld(true);
    for (const c of chunks) if (c.mesh) box.union(c.mesh.geometry.boundingBox);
    model.rotation.y = keepRotation; model.position.copy(keepPosition); model.updateMatrixWorld(true);
    // (card THREE-PHYS: while objects are bodies they are not in the merged meshes; the model's size stays as it was)
    if (!box.isEmpty() && !physOwned.size) bounds.copy(box);
    refitLights();
    for (const f of modelHooks) { try { f(sf); } catch (e) { const w = whereOf(e); note('error', `${e.name}: ${e.message}`, w.source, w.line, w.column); } }
    if (!firstModelFrame && objects.size) firstModelFrame = performance.now();
}

// ---------------------------------------------------------------- following LiveExport's folder
let liveVersion = 0, liveBusy = false, liveAgain = false, loadedOnce = false;
let loading = { total: 0, done: 0 };
const startedAt = performance.now();
let firstModelFrame = 0, firstModelDrawn = 0;
async function syncLive() {
    if (liveBusy) { liveAgain = true; return; }
    liveBusy = true;
    try {
        do {
            liveAgain = false;
            const r = await fetch(`/live/state.json?s=${++liveVersion}`);
            if (!r.ok) break;
            const state = await r.json();
            const wanted = new Map(state.objects.map((o) => [o.id, o]));
            const gone = [...objects.keys()].filter((id) => !wanted.has(id));
            for (const id of gone) { removeObjectParts(id); objects.delete(id); }
            const todo = state.objects.filter((o) => { const had = objects.get(o.id); return !had || had.version !== o.version || had.file !== o.file; });
            loading = { total: todo.length, done: 0 };
            let next = 0, lastRebuild = performance.now();
            const worker = async () => {
                while (next < todo.length) {
                    const o = todo[next++];
                    let parts = [];
                    try {
                        const resp = await fetch(`/live/${o.file}?v=${o.version}`);
                        if (resp.ok) parts = readGlb(await resp.arrayBuffer());
                    } catch (e) { note('warning', `object ${o.id}: ${e.message}`, '', 0, 0); }
                    const prefer = removeObjectParts(o.id);
                    if (!objects.has(o.id)) objects.set(o.id, { chunks: new Set(), triangles: 0 });
                    Object.assign(objects.get(o.id), { file: o.file, version: o.version, name: o.name, parts });
                    for (const p of parts) p.info = partInfo(o.id, o.name, p);
                    addObjectParts(o.id, parts, prefer);
                    ++loading.done;
                    // A big model shows while it loads: merged again every 1.5 s (the first time after the first few hundred).
                    if (performance.now() - lastRebuild > (loadedOnce ? 1500 : 700)) { rebuildChunks(); lastRebuild = performance.now(); }
                }
            };
            await Promise.all(Array.from({ length: 12 }, worker));
            rebuildChunks();
            loadedOnce = true;
            post({ type: 'loaded', objects: objects.size, triangles: totalTriangles, ms: Math.round(performance.now() - startedAt), changed: todo.length, removed: gone.length });
        } while (liveAgain);
    } catch (e) {
        note('error', `loading the model: ${e.message}`, '', 0, 0);
    } finally {
        liveBusy = false;
    }
}

// ---------------------------------------------------------------- the scene code (sf)
let frameHooks = [];
let modelHooks = [];
let sunHooks = [];
let fittedLights = [];
let sceneObjects = [];   // what the scene added, taken away when another scene is loaded
let sceneName = '';
let duration = 10;
const defaultLights = [];

// The sun: `sun` is what the scene shows (sf.sun): the document's, or a presentation stop's while it is on. Every change
// goes through setSun, so the scene's own things (a sky, a light's direction) follow by sf.onSun. `moving`: it is on its
// way (a stop's sun going round) and more changes come with the next frames.
const docSun = sun.clone();
let sunMoving = false;
function setSun(dir, moving = false) {
    const to = dir.clone().normalize();
    if (sun.distanceToSquared(to) < 1e-14 && moving === sunMoving) return;
    sun.copy(to);
    sunMoving = moving;
    for (const f of sunHooks) { try { f(moving); } catch (e) { const w = whereOf(e); note('error', `${e.name}: ${e.message}`, w.source, w.line, w.column); } }
    refitLights();
}

// A small scene (a sky) made into the light all round (sf.bakeEnvironment). The generator is kept for the next time, the
// picture before is freed; an environment image chosen meanwhile stays.
let baked = null;   // { pmrem, target }
function bakeEnvironment(from) {
    if (baked && scene.environment !== baked.target.texture) return false;
    if (!baked) baked = { pmrem: new THREE.PMREMGenerator(renderer), target: null };
    const target = baked.pmrem.fromScene(from, 0, 0.1, 100);
    if (baked.target) baked.target.dispose();
    baked.target = target;
    scene.environment = target.texture;
    return true;
}
function dropBaked() {
    if (!baked) return;
    if (baked.target) baked.target.dispose();
    baked.pmrem.dispose();
    baked = null;
}

async function loadEnvironment(path, o) {
    const ext = (path.match(/\.([A-Za-z0-9]+)$/) || ['', ''])[1].toLowerCase();
    const loader = ext === 'hdr' ? new HDRLoader() : ext === 'exr' ? new EXRLoader() : texLoader;
    const version = sceneVersion;
    ++imagesPending;
    try {
        const tex = await loader.loadAsync(userUrl(path));
        if (version !== sceneVersion) { tex.dispose(); return null; }  // another scene came meanwhile
        tex.mapping = THREE.EquirectangularReflectionMapping;
        if (loader === texLoader) tex.colorSpace = THREE.SRGBColorSpace;
        const pmrem = new THREE.PMREMGenerator(renderer);
        const env = pmrem.fromEquirectangular(tex).texture;
        pmrem.dispose();
        if (scene.environment && scene.environment.dispose) scene.environment.dispose();
        scene.environment = env;
        scene.environmentIntensity = o.intensity === undefined ? 1 : Number(o.intensity);
        const turn = ((Number(o.rotation) || 0) * Math.PI) / 180;
        scene.environmentRotation.set(0, turn, 0);
        if (o.background) {
            if (scene.background && scene.background.isTexture && scene.background.dispose) scene.background.dispose();
            scene.background = tex;
            scene.backgroundRotation.set(0, turn, 0);
            scene.backgroundIntensity = o.backgroundIntensity === undefined ? scene.environmentIntensity : Number(o.backgroundIntensity);
            scene.backgroundBlurriness = Number(o.blur) || 0;
        } else tex.dispose();
        environmentInfo = { path, intensity: scene.environmentIntensity, rotation: Number(o.rotation) || 0, background: !!o.background };
        return env;
    } catch (e) {
        missingImages.add(path);
        note('warn', `environment image not found or not readable: ${path} (${e.message || e})`);
        return null;
    } finally { --imagesPending; }
}
let environmentInfo = null;

const sf = {
    THREE,
    // Card WEBGPU: 'webgl', 'webgpu' or 'webgl2' (a WebGPU scene drawn through WebGL 2 where the system has no WebGPU).
    backend: BACKEND,
    scene, renderer, model, bounds, sun, views,
    get camera() { return camera; },
    get duration() { return duration; },
    set duration(v) { const n = Number(v); if (n > 0) duration = n; },
    onFrame(f) { if (typeof f === 'function') frameHooks.push(f); },
    // Card SCENE-GEOM: staging (a ground, a sky, water, a backdrop) marked so: not counted as objects the model lacks.
    // Returns the object, so scene.add(sf.stage(ground)) works.
    stage(o) { if (o && o.userData) o.userData.sfStage = true; return o; },
    onModel(f) { if (typeof f === 'function') { modelHooks.push(f); } },
    // The sun moved (the Sun settings, a presentation's stop, the sun going round while a stop stays): fn(moving), sf.sun
    // already the new one. Lights put by sf.fitShadow without a direction follow by themselves; one with a direction
    // follows when that same Vector3 is changed here. moving: more comes with the next frames (leave slow work for the end).
    onSun(f) { if (typeof f === 'function') sunHooks.push(f); },
    // A small scene of its own (a Sky) drawn into scene.environment, the light all round; again when it changed. false
    // when the light all round is something else by now (an environment image).
    bakeEnvironment(from) { return bakeEnvironment(from); },
    // Card THREE-MAT3: draw each frame yourself (an EffectComposer: bloom ...), fn(camera); null: the usual
    // renderer.render(scene, camera). Used for the window, pictures and videos alike (the renderer is at their size).
    onRender(f) { renderHook = typeof f === 'function' ? f : null; },
    // Card THREE-PLAY: the interactive mode. sf.play('walk' | 'scene' | {mode, at, yaw}) starts it, sf.play(false) ends
    // it (Esc too); sf.playing: 'walk', 'scene' or null. While it is on, the keyboard and the mouse are the scene's:
    // sf.onKey(fn(event, down)), sf.onPointer(fn(event)) (pointerdown / pointermove / pointerup / wheel; event.locked
    // when the pointer is captured), sf.keys (the codes held: 'KeyW', 'Space', 'ArrowUp' ...); sf.onPlay(fn(on, mode));
    // onFrame's time runs on from when it started (not round sf.duration); sf.walker the first-person walker in 'walk'.
    play(o) {
        if (o === false || o === null) { stopPlay('scene'); return null; }
        startPlay(typeof o === 'string' ? { mode: o } : (o || {}));
        return play ? play.mode : null;
    },
    get playing() { return play ? play.mode : null; },
    get keys() { return keysDown; },
    get walker() { return play && play.walker ? play.walker : null; },
    onKey(f) { if (typeof f === 'function') keyHooks.push(f); },
    onPointer(f) { if (typeof f === 'function') pointerHooks.push(f); },
    onPlay(f) { if (typeof f === 'function') playHooks.push(f); },
    // A material's parts get attribute sfCell (see wantsCells): their object, height and distance along the surface.
    surfaceCells(m) { if (m && !wantsCells(m)) { m.userData.sfCells = true; cellsPending = true; } },
    // A directional light put on the sun's side of the model, its shadow camera fitted round the model (again whenever
    // the model changes). distance: how far out, in model radii.
    fitShadow(light, options = {}) {
        fittedLights = fittedLights.filter((x) => x.light !== light);
        fittedLights.push({ light, options });
        fitLight(light, options);
        return light;
    },
    // The model turned about the vertical line through its middle (radians); sf.spin(2 * Math.PI * t / sf.duration).
    spin(angle) {
        const c = bounds.getCenter(new THREE.Vector3());
        model.rotation.set(0, angle, 0);
        const cs = Math.cos(angle), sn = Math.sin(angle);
        model.position.set(c.x - (cs * c.x + sn * c.z), 0, c.z - (-sn * c.x + cs * c.z));
    },
    // The model's size: the radius of the sphere round it and its middle.
    get radius() { return bounds.getBoundingSphere(new THREE.Sphere()).radius; },
    get center() { return bounds.getCenter(new THREE.Vector3()); },
    // Size for big things (sky, water, ground): far enough to fill the view, inside the far plane.
    get far() { return activeCamera().far; },
    log(...args) { note('info', args.join(' '), '', 0, 0); },
    // Card THREE-MAT. Materials are automatic (materials.js); sf.material(match, material) gives the objects `match`
    // picks any three.js material (later calls win). match: a layer name ("Glass": that layer at any depth and its
    // sublayers) or path ("Facade::Glass"), an object name or a building kind ("window"); or {layer}, {name}, {kind},
    // {color: '#rrggbb' | [r, g, b], tolerance}, {ids: [..]}, {userText: {key: value}}; or a function (info) => bool,
    // info = {id, name, layer, userText, archKind, color (linear rgb), hex, opacity, metallic, roughness, pane}.
    material(match, material) {
        if (material && !material.isMaterial && typeof material === 'object' && !Array.isArray(material)) material = materialFromSpec(material);
        if (!material || !material.isMaterial) throw new Error('sf.material: the second argument is a three.js material (new THREE.MeshPhysicalMaterial({...}) or sf.preset(name)) or {map, tile, ...}');
        if (!material.userData.keepSide) material.side = THREE.DoubleSide;  // open surfaces are seen from both sides (userData.keepSide: as given)
        material.shadowSide = THREE.FrontSide;
        overrides.push({ test: matcherOf(match), material, match: describeMatch(match) });
        return material;
    },
    // A ready material by name: 'glass', 'clear glass', 'tinted glass', 'frosted glass', 'steel', 'brushed steel',
    // 'polished metal', 'stainless steel', 'aluminium', 'dark metal', 'copper', 'brass', 'gold', 'concrete', 'plaster',
    // 'stone', 'marble', 'brick', 'wood', 'roof', 'water', 'light', 'plastic', 'rubber'.
    preset(name) { return preset(name); },
    get presets() { return Object.keys(presets); },
    // Card THREE-TEX: one of the user's own images as a texture (a path, absolute or the 3dm folder's), its size on the
    // surface in metres: sf.texture('bricks.png', { tile: [0.24, 0.12], rotation: 0, offset: [0, 0], colour: true }).
    texture(path, o = {}) {
        const t = imageTexture(String(path), o.colour !== false && o.color !== false);
        if (!t) throw new Error(`sf.texture: ${path} could not be read`);
        return placeTexture(t, o);
    },
    // An environment image (the user's .hdr, .exr, or a .jpg / .png panorama) for the light all round, and the
    // background if asked: sf.environment('studio.hdr', { intensity: 1, rotation: 0 (degrees), background: false,
    // blur: 0 }). Waits for the file before pictures and videos.
    environment(path, o = {}) { return loadEnvironment(String(path), o); },
    // false: glass casts no shadow at all (the light colour pass is skipped: a little faster on big models).
    get glassShadows() { return glassShadows; },
    set glassShadows(v) { glassShadows = !!v; },
    // false: no automatic materials, every object its colour (unless sf.material says otherwise).
    get autoMaterials() { return autoMaterials; },
    set autoMaterials(v) { autoMaterials = !!v; },
    // The layers: [{path, objects, triangles, color}] (color: the first object's, #rrggbb).
    get layers() {
        const by = new Map();
        for (const o of objects.values())
            for (const p of o.parts || []) {
                const l = p.info.layer;
                if (!by.has(l)) by.set(l, { path: l, ids: new Set(), triangles: 0, color: p.info.hex });
                const e = by.get(l);
                e.ids.add(p.info.id);
                e.triangles += p.index.length / 3;
            }
        return [...by.values()].map((e) => ({ path: e.path, objects: e.ids.size, triangles: e.triangles, color: e.color }));
    },
    // The objects `match` picks (as sf.material's): [{id, name, layer, box: THREE.Box3 in the page's metres}].
    objectsOn(match) {
        const test = matcherOf(match), out = [];
        for (const [id, o] of objects) {
            const hit = (o.parts || []).filter((p) => test(p.info));
            if (!hit.length) continue;
            const box = new THREE.Box3();
            for (const p of hit) for (let k = 0; k < p.position.length; k += 3) box.expandByPoint(new THREE.Vector3(p.position[k], p.position[k + 1], p.position[k + 2]));
            out.push({ id, name: hit[0].info.name, layer: hit[0].info.layer, box });
        }
        return out;
    },
};
window.sf = sf;

function fitLight(light, options) {
    const s = bounds.getBoundingSphere(new THREE.Sphere());
    const r = Math.max(s.radius, 0.5);
    const dir = (options.direction || sun).clone().normalize();
    const dist = r * (options.distance || 3);
    light.position.copy(s.center).addScaledVector(dir, dist);
    if (light.target) { light.target.position.copy(s.center); if (!light.target.parent) scene.add(light.target); }
    if (light.shadow && light.shadow.camera && light.shadow.camera.isOrthographicCamera) {
        const sc = light.shadow.camera;
        const m = r * (options.margin || 1.15);
        sc.left = -m; sc.right = m; sc.top = m; sc.bottom = -m;
        // far enough for where the shadows fall on the ground: a low sun throws them well behind the model
        const deep = Math.max(r * 1.5, r + (bounds.max.y - bounds.min.y) / Math.max(dir.y, 0.05));
        sc.near = Math.max(0.01, dist - r * 1.5); sc.far = dist + deep;
        sc.updateProjectionMatrix();
        const size = options.mapSize || 4096;
        if (light.shadow.mapSize.x !== size || light.shadow.mapSize.y !== size) {   // (not on every step of a moving sun)
            light.shadow.mapSize.set(size, size);
            if (light.shadow.map) { light.shadow.map.dispose(); light.shadow.map = null; }
        }
        light.shadow.bias = options.bias !== undefined ? options.bias : -0.00015 * (3 * r) / (r * 1.5 + deep);   // the same length whatever the depth
        light.shadow.normalBias = options.normalBias !== undefined ? options.normalBias : (2 * m / size) * 1.5;
        light.shadow.radius = options.radius !== undefined ? options.radius : 3;
    }
}
function refitLights() { for (const { light, options } of fittedLights) fitLight(light, options); }

function addDefaultLights() {
    if (defaultLights.length) return;
    const hemi = new THREE.HemisphereLight(0xf4f6ff, 0x8f887c, 1.6);
    const key = new THREE.DirectionalLight(0xffffff, 2.2);
    key.castShadow = true;
    defaultLights.push(hemi, key);
    scene.add(hemi, key);
    scene.background = new THREE.Color(0xdfe2e5);
    fittedLights.push({ light: key, options: {} });
    fitLight(key, {});
}
function removeDefaultLights() {
    for (const l of defaultLights) { scene.remove(l); if (l.target) scene.remove(l.target); fittedLights = fittedLights.filter((x) => x.light !== l); if (l.dispose) l.dispose(); }
    defaultLights.length = 0;
}

function disposeTree(o) {
    o.traverse((x) => {
        if (x.geometry) x.geometry.dispose();
        const ms = Array.isArray(x.material) ? x.material : x.material ? [x.material] : [];
        for (const m of ms) { for (const v of Object.values(m)) if (v && v.isTexture) v.dispose(); m.dispose(); }
        if (x.dispose && !x.isScene && x !== o) { try { x.dispose(); } catch (e) { /* ok */ } }
    });
    if (o.dispose) { try { o.dispose(); } catch (e) { /* ok */ } }
}

function resetForScene() {
    for (const o of sceneObjects) { scene.remove(o); disposeTree(o); }
    sceneObjects = [];
    removeDefaultLights();
    frameHooks = []; modelHooks = []; sunHooks = []; fittedLights = [];
    dropBaked();
    if (scene.environment && scene.environment.dispose) scene.environment.dispose();
    if (scene.background && scene.background.isTexture && scene.background.dispose) scene.background.dispose();
    scene.background = null; scene.environment = null; scene.fog = null;
    scene.environmentIntensity = 1; scene.backgroundIntensity = 1; scene.backgroundBlurriness = 0;
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1.0;
    renderer.shadowMap.enabled = true;
    duration = 10;
    model.rotation.set(0, 0, 0); model.position.set(0, 0, 0); model.scale.set(1, 1, 1); model.visible = true;
    // Fresh materials: what the last scene changed on them goes away, and its sf.material overrides.
    for (const m of materials.values()) m.dispose();
    materials.clear();
    for (const o of overrides) { try { o.material.dispose(); } catch (e) { /* ok */ } }
    overrides.length = 0;
    autoMaterials = true;
    glassShadows = true;
    environmentInfo = null;
    renderHook = null;
    keyHooks = []; pointerHooks = []; playHooks = [];
    if (play && play.mode === 'scene') stopPlay('scene changed');
    for (const k of [...groupInfo.keys()]) if (k.startsWith('o:')) groupInfo.delete(k);
    for (const c of chunks) if (c.mesh && !c.key.startsWith('o:')) { c.mesh.material = materialFor(c.key); c.mesh.castShadow = castsShadow(c.mesh.material); c.mesh.receiveShadow = true; }
}

// The chunks with the materials now chosen: regrouped when overrides or the automatic switch moved parts; otherwise each
// chunk's material set again (with UVs added where a new material has textures).
function applyMaterials() {
    if (regroupAll()) return;
    for (const c of chunks) {
        if (!c.mesh) continue;
        const m = materialFor(c.key);
        // A material with textures on a chunk made without coordinates: the chunk is made again with them.
        if (needsUv(m) && !c.mesh.geometry.attributes.uv) { c.dirty = true; continue; }
        if (wantsCells(m) && !c.mesh.geometry.attributes.sfCell) { c.dirty = true; continue; }
        c.mesh.material = m;
        c.mesh.castShadow = castsShadow(m);
    }
    rebuildChunks();
}

let sceneVersion = 0;
async function loadScene(version) {
    resetForScene();
    sceneError = null;
    const before = new Set(scene.children);
    const errorsBefore = log.length;
    let setup = null;
    try {
        // A module script, not import(): WebKit gives a syntax error's line to window.onerror this way.
        const mod = await new Promise((resolve, reject) => {
            const key = `__sfScene${version}`;
            const el = document.createElement('script');
            el.type = 'module';
            el.textContent = `import * as m from '/scene/current.js?v=${version}'; window['${key}'](m);`;
            const gone = () => reject(new Error('the scene did not load (a syntax error, or an import that was not found)'));
            const timer = setTimeout(gone, 30000);   // a slow machine took more than 8 s
            const once = (ev) => {
                if (!String(ev.filename || '').includes('/scene/') && !/module (specifier|name)/i.test(ev.message || '')) return;   // (a library's name not known is told of the page)
                clearTimeout(timer); window.removeEventListener('error', once);
                reject(Object.assign(new Error(ev.message), { line: ev.lineno, column: ev.colno, sourceURL: ev.filename, reported: true }));
            };
            window[key] = (m) => { clearTimeout(timer); window.removeEventListener('error', once); delete window[key]; resolve(m); };
            el.addEventListener('error', () => { clearTimeout(timer); window.removeEventListener('error', once); reject(new Error('the scene could not be loaded')); });
            window.addEventListener('error', once);
            document.head.appendChild(el);
            setTimeout(() => el.remove(), 0);
        });
        // Card WEBGPU: the scene wants the other renderer: the host loads the page again for it, and the scene with it.
        // Card ENV: 'environment' is the environment page (env/env.html).
        const asked = String(mod.renderer || 'webgl').toLowerCase();
        const wants = asked === 'webgpu' || asked === 'environment' ? asked : 'webgl';
        if (wants !== PAGE_RENDERER) {
            post({ type: 'renderer', want: wants, version });
            return { ok: true, reloading: wants };
        }
        setup = mod.default || mod.setup;
        if (typeof setup !== 'function') throw new Error('the scene has no "export default function setup(sf)"');
        sceneName = mod.name || '';
        const r = setup(sf);
        if (r && typeof r.then === 'function') await r;
        // Materials chosen in Sophicfire (render_window op=material) come after the scene's own.
        if (typeof mod.materials === 'function') mod.materials(sf);
        applyMaterials();
        sceneObjects = scene.children.filter((o) => !before.has(o));
        refitLights();
        for (const f of modelHooks) f(sf);
        geomSignature = '';
        checkSceneGeometry(true);
    } catch (e) {
        sceneObjects = scene.children.filter((o) => !before.has(o));
        const w = e.reported ? { source: e.sourceURL, line: e.line, column: e.column } : whereOf(e);
        if (!e.reported) note('error', `${e.name || 'Error'}: ${e.message}`, w.source || '/scene/current.js', w.line, w.column);
        sceneError = { text: `${e.name && e.name !== 'Error' ? e.name + ': ' : ''}${e.message}`, line: w.line || 0, column: w.column || 0 };
        // The model still shows, with plain lights.
        resetForScene();
        addDefaultLights();
        applyMaterials();
    }
    const errors = log.slice(errorsBefore).filter((x) => x.level === 'error');
    post({ type: 'scene', ok: !sceneError, error: sceneError, errors: errors.length, version });
    return { ok: !sceneError, error: sceneError };
}

// ---------------------------------------------------------------- the camera from the viewport
function setCamera(c) {
    parallel = !!c.parallel;
    // The vertical stays up: OrbitControls turns about camera.up as it was when it was made, so the viewport's own up
    // (tilted whenever it looks down at the model) is not copied, or a drag would turn about a slanted axis.
    camera.up.set(0, 1, 0);
    camera.position.fromArray(c.eye);
    target.fromArray(c.target);
    // Looking straight down or up (Top, Bottom): moved a hair off the vertical, towards the side the viewport's up
    // points away from, so the picture keeps the viewport's turn.
    const dir = target.clone().sub(camera.position);
    const len = dir.length();
    if (len > 0 && Math.abs(dir.y) / len > 0.99999) {
        const up = new THREE.Vector3().fromArray(c.up); up.y = 0;
        if (up.lengthSq() < 1e-12) up.set(0, 0, -1);
        camera.position.addScaledVector(up.normalize(), -len * 1e-4 * (dir.y < 0 ? 1 : -1));
    }
    camera.lookAt(target);
    controls.target.copy(target);
    if (c.fov) camera.fov = c.fov;
    if (parallel) {
        orthoHeight = c.height || orthoHeight;
        const d = camera.position.distanceTo(target);
        orthoPerMetre = d > 0 ? orthoHeight / d : 0;
        syncOrthoFromPerspective();
    }
    setAspect(framing ? framing.w : window.innerWidth, framing ? framing.h : window.innerHeight);
    controls.update();
}

// The user's own camera (Follow viewport off), kept over the page loading again: a scene that draws with WebGPU after one
// that draws with WebGL, or the other way round.
window.addEventListener('pagehide', () => {
    try {
        if (follow || show) sessionStorage.removeItem('sfCamera');
        else sessionStorage.setItem('sfCamera', JSON.stringify({ time: Date.now(), camera: window.sfHost.cameraNow() }));
    } catch (e) { /* no storage */ }
});
function keptCamera() {
    try {
        const k = JSON.parse(sessionStorage.getItem('sfCamera') || 'null');
        return k && k.camera && Date.now() - k.time < 60000 ? k.camera : null;
    } catch (e) { return null; }
}

// ---------------------------------------------------------------- time and drawing
let fps = 0, frames = 0, fpsSince = performance.now(), lastT = 0;
let framing = null;   // {w, h}: frames rendered one by one for a picture or a video, the live loop paused
let lastDraw = performance.now();
const clockStart = performance.now();

function keepSkyRound(cam) {
    // A Sky (or anything marked keepAroundCamera) stays centred on the camera and inside the far plane.
    for (const o of scene.children)
        if (o.isSky || (o.userData && o.userData.keepAroundCamera)) {
            o.position.copy(cam.position);
            if (o.isSky) o.scale.setScalar(cam.far * 0.5);
        }
}

function runFrame(t, dt) {
    for (const f of frameHooks) {
        try { f(t, dt); } catch (e) {
            const w = whereOf(e);
            note('error', `${e.name}: ${e.message} (in onFrame)`, w.source, w.line, w.column);
            frameHooks = frameHooks.filter((x) => x !== f);
        }
    }
    if (cellsPending) { cellsPending = false; applyMaterials(); }
}

// ---------------------------------------------------------------- glass shadows (card THREE-MAT2)
// three.js has no coloured shadows. The glass is drawn from the main sun's shadow camera into a "light colour" map,
// each pane multiplying white by the colour it lets through (so layered panes multiply), and into a depth map (the
// nearest glass). Every lit material is patched (onBeforeCompile): the main sun's direct light is multiplied by that
// colour where the surface lies behind the glass as the sun sees it. Opaque shadows stay as they are.
let glassShadows = true;
let glassKey = '';  // what the glass maps were last drawn for
const GLASS_LAYER = 7, GLASS_SIZE = 2048;
const glassColorRT = new THREE.WebGLRenderTarget(GLASS_SIZE, GLASS_SIZE, { depthBuffer: false });
const glassDepthRT = new THREE.WebGLRenderTarget(GLASS_SIZE, GLASS_SIZE);
glassDepthRT.depthTexture = new THREE.DepthTexture(GLASS_SIZE, GLASS_SIZE);
const glassUniforms = {
    sfGlassOn: { value: 0 }, sfGlassColor: { value: glassColorRT.texture }, sfGlassDepth: { value: glassDepthRT.depthTexture },
    sfGlassMatrix: { value: new THREE.Matrix4() }, sfGlassDir: { value: new THREE.Vector3(0, 1, 0) }, sfGlassTexel: { value: 1 / GLASS_SIZE },
};
const GLASS_VARYING = 'varying vec3 vSfWorld;\n';
const GLASS_FUNCS = `
uniform float sfGlassOn; uniform sampler2D sfGlassColor; uniform sampler2D sfGlassDepth; uniform mat4 sfGlassMatrix;
uniform vec3 sfGlassDir; uniform float sfGlassTexel;
vec3 sfGlassTint() {
    if (sfGlassOn < 0.5) return vec3(1.0);
    vec4 p = sfGlassMatrix * vec4(vSfWorld, 1.0);
    vec3 c = p.xyz / p.w;
    if (c.x <= 0.0 || c.x >= 1.0 || c.y <= 0.0 || c.y >= 1.0 || c.z >= 1.0) return vec3(1.0);
    vec3 sum = vec3(0.0);
    for (int k = 0; k < 5; k++) {
        vec2 o = k == 0 ? vec2(0.0) : vec2(k == 1 ? 1.5 : k == 2 ? -1.5 : 0.0, k == 3 ? 1.5 : k == 4 ? -1.5 : 0.0) * sfGlassTexel;
        float d = texture2D(sfGlassDepth, c.xy + o).r;
        sum += c.z > d + 0.0015 ? texture2D(sfGlassColor, c.xy + o).rgb : vec3(1.0);
    }
    return sum / 5.0;
}
vec3 sfGlassLight(vec3 dir) { return dot(dir, sfGlassDir) > 0.9995 ? sfGlassTint() : vec3(1.0); }
`;
const litChunk = (() => {
    const src = THREE.ShaderChunk.lights_fragment_begin;
    const at = src.indexOf('#if ( NUM_DIR_LIGHTS > 0 ) && defined( RE_Direct )');
    const call = src.indexOf('RE_Direct( directLight', at);
    if (at < 0 || call < 0) return null;
    return src.slice(0, call) + 'directLight.color *= sfGlassLight( directLight.direction );\n\t\t' + src.slice(call);
})();
const WORLD_POS = `
vSfWorld = ( modelMatrix * vec4( transformed, 1.0 ) ).xyz;
#ifdef USE_INSTANCING
    vSfWorld = ( modelMatrix * instanceMatrix * vec4( transformed, 1.0 ) ).xyz;
#endif
`;
function patchForGlass(m) {
    if (!m || m.userData.sfGlass || !litChunk || PAGE_RENDERER === 'webgpu') return;  // GLSL patches: WebGL only
    const lit = m.isMeshStandardMaterial || m.isMeshPhongMaterial || m.isMeshLambertMaterial || m.isMeshToonMaterial;
    if (!lit && !m.isShadowMaterial) return;
    m.userData.sfGlass = true;
    const before = m.onBeforeCompile, key = m.customProgramCacheKey;
    m.onBeforeCompile = (shader, r) => {
        if (before) before.call(m, shader, r);
        if (!shader.vertexShader.includes('#include <project_vertex>')) return;
        Object.assign(shader.uniforms, glassUniforms);
        shader.vertexShader = GLASS_VARYING + shader.vertexShader.replace('#include <project_vertex>', '#include <project_vertex>' + WORLD_POS);
        let f = shader.fragmentShader.replace('#include <common>', '#include <common>\n' + GLASS_VARYING + GLASS_FUNCS);
        if (m.isShadowMaterial) {
            // The see-through floor: where coloured light falls, show it (the background seen through the tint).
            f = f.replace('gl_FragColor = vec4( color, opacity * ( 1.0 - getShadowMask() ) );',
                          `gl_FragColor = vec4( color, opacity * ( 1.0 - getShadowMask() ) );
                           { vec3 t = sfGlassTint(); float a = (1.0 - min(min(t.r, t.g), t.b)) * (1.0 - getShadowMask());
                             if (a > 0.003) gl_FragColor = vec4(mix(gl_FragColor.rgb, t * 0.9, a / max(a + gl_FragColor.a, 1e-4)), max(gl_FragColor.a, a * 0.85)); }`);
        } else f = f.replace('#include <lights_fragment_begin>', litChunk);
        shader.fragmentShader = f;
    };
    m.customProgramCacheKey = () => 'sfglass1' + (key ? key.call(m) : '');
    m.needsUpdate = true;
}
// The colour a glass material lets through, for its shadow: clear glass about 12 % less light, tinted glass its tint,
// frosted glass lighter (its light is spread), a see-through colour by its opacity.
const glassPassMats = new WeakMap();
function glassPassMaterial(m) {
    let g = glassPassMats.get(m);
    if (!g) {
        g = new THREE.MeshBasicMaterial({ side: THREE.DoubleSide, blending: THREE.CustomBlending, blendEquation: THREE.AddEquation,
                                          blendSrc: THREE.DstColorFactor, blendDst: THREE.ZeroFactor, depthTest: false, depthWrite: false,
                                          transparent: true, toneMapped: false, fog: false });
        glassPassMats.set(m, g);
    }
    const c = new THREE.Color(1, 1, 1);
    if (m.transmission > 0) {
        c.copy(m.color);
        if (m.attenuationColor && Number.isFinite(m.attenuationDistance) && m.attenuationDistance > 0)
            c.multiply(new THREE.Color(1, 1, 1).lerp(m.attenuationColor, Math.min(1, (m.thickness || 0) / m.attenuationDistance)));
        c.multiplyScalar(0.88 * Math.min(1, m.transmission));   // what is not let through is reflected or absorbed
        if (m.roughness > 0.2) c.lerp(new THREE.Color(1, 1, 1), 0.35);
    } else c.set(1, 1, 1).lerp(m.color.clone().multiplyScalar(0.85), m.opacity);
    g.color.copy(c);
    return g;
}
const glassDepthMat = new THREE.MeshBasicMaterial({ side: THREE.DoubleSide, colorWrite: false });
function mainSun() {
    for (const { light } of fittedLights) if (light.isDirectionalLight && light.castShadow && light.visible) return light;
    let found = null;
    scene.traverseVisible((o) => { if (!found && o.isDirectionalLight && o.castShadow) found = o; });
    return found;
}
function glassPass(cam) {
    glassUniforms.sfGlassOn.value = 0;
    scene.traverse((o) => { if (o.material) for (const m of Array.isArray(o.material) ? o.material : [o.material]) patchForGlass(m); });
    if (!glassShadows || PAGE_RENDERER === 'webgpu') return;  // not yet with WebGPU (card WEBGPU)
    const sun = mainSun();
    if (!sun) return;
    const glass = chunks.filter((c) => c.mesh && c.mesh.visible && isGlassy(c.mesh.material));
    if (!glass.length) return;
    sun.updateMatrixWorld(); if (sun.target) sun.target.updateMatrixWorld();
    sun.shadow.updateMatrices(sun);
    const shadowCam = sun.shadow.camera;
    const dir = sun.getWorldPosition(new THREE.Vector3()).sub(sun.target ? sun.target.getWorldPosition(new THREE.Vector3()) : new THREE.Vector3());
    cam.updateMatrixWorld();
    glassUniforms.sfGlassDir.value.copy(dir).transformDirection(cam.matrixWorldInverse);
    // The maps are the sun's view of the glass: drawn again only when the sun, its shadow camera or the glass changed
    // (not when the camera moves).
    const key = sun.shadow.matrix.elements.map((v) => v.toFixed(6)).join(',') + '|' +
                glass.map((c) => `${c.mesh.id}:${c.mesh.material.uuid}:${c.mesh.material.version}:${c.mesh.matrixWorld.elements[12]}`).join(',');
    if (key === glassKey) { glassUniforms.sfGlassOn.value = 1; return; }
    glassKey = key;
    const keep = { target: renderer.getRenderTarget(), clear: renderer.getClearColor(new THREE.Color()), alpha: renderer.getClearAlpha(),
                   background: scene.background, fog: scene.fog, layers: shadowCam.layers.mask, autoClear: renderer.autoClear,
                   shadow: renderer.shadowMap.autoUpdate, overrideMaterial: scene.overrideMaterial };
    scene.background = null; scene.fog = null; renderer.autoClear = true; renderer.shadowMap.autoUpdate = false;
    shadowCam.layers.set(GLASS_LAYER);
    const mats = new Map();
    for (const c of glass) { c.mesh.layers.enable(GLASS_LAYER); mats.set(c.mesh, c.mesh.material); }
    try {
        renderer.setClearColor(0xffffff, 1);
        for (const c of glass) c.mesh.material = glassPassMaterial(mats.get(c.mesh));
        renderer.setRenderTarget(glassColorRT); renderer.render(scene, shadowCam);
        for (const c of glass) c.mesh.material = glassDepthMat;
        renderer.setRenderTarget(glassDepthRT); renderer.render(scene, shadowCam);
    } finally {
        for (const [mesh, m] of mats) { mesh.material = m; mesh.layers.disable(GLASS_LAYER); }
        shadowCam.layers.mask = keep.layers;
        renderer.setRenderTarget(keep.target); renderer.setClearColor(keep.clear, keep.alpha);
        scene.background = keep.background; scene.fog = keep.fog; renderer.autoClear = keep.autoClear; renderer.shadowMap.autoUpdate = keep.shadow;
    }
    glassUniforms.sfGlassMatrix.value.copy(sun.shadow.matrix);
    glassUniforms.sfGlassOn.value = 1;
}

// ---------------------------------------------------------------- interactive mode (card THREE-PLAY)
// While on, the keyboard and the mouse go to the page: the built-in first-person walk ('walk': WASD or the arrows,
// the mouse to look, Space to jump, Shift to run; walk.js) or the scene's own handlers ('scene': sf.onKey, sf.onPointer).
// OrbitControls are off, the camera no longer follows the viewport, time runs on. Esc ends it.
let play = null;   // { mode, elapsed, walker, built, dirtySince }
let keyHooks = [], pointerHooks = [], playHooks = [];
const keysDown = new Set();
let helpBox = null;
const WALK_KEYS = { forward: ['KeyW', 'ArrowUp'], back: ['KeyS', 'ArrowDown'], left: ['KeyA', 'ArrowLeft'], right: ['KeyD', 'ArrowRight'],
                    run: ['ShiftLeft', 'ShiftRight'], jump: ['Space'] };
function walkInput() {
    const i = {};
    for (const k in WALK_KEYS) i[k] = WALK_KEYS[k].some((c) => keysDown.has(c));
    return i;
}
// The walker with the model's triangles (only what is shown; things under 5 cm across are walked through).
function makeWalker() {
    const t0 = performance.now();
    // The ground the scenes draw at the model's foot is walked on everywhere round it.
    const w = createWalker(THREE, Octree, Capsule, { ground: bounds.min.y });
    w.begin();
    model.updateMatrixWorld(true);
    for (const o of objects.values()) for (const p of o.parts || []) if (shownPart(p)) w.addMesh(p.position, p.index, model.matrixWorld, 0.05);
    w.build();
    return { w, ms: Math.round(performance.now() - t0) };
}
function startPlay(o) {
    const mode = o.mode === 'scene' ? 'scene' : 'walk';
    if (play) stopPlay('restart', true);
    if (o.view) {
        const v = views.find((x) => x.name.toLowerCase() === String(o.view).toLowerCase());
        if (v) setCamera(Object.assign({}, v, { force: true }));
    }
    follow = false;
    parallel = false;
    controls.enabled = false;
    play = { mode, elapsed: 0, walker: null, built: 0, dirtySince: 0 };
    if (mode === 'walk') {
        const { w, ms } = makeWalker();
        play.walker = w; play.built = ms;
        const eye = o.at ? new THREE.Vector3().fromArray(o.at) : camera.position.clone();
        const dir = camera.getWorldDirection(new THREE.Vector3());
        const yaw = o.yaw !== undefined ? (o.yaw * Math.PI) / 180 : Math.atan2(-dir.x, -dir.z);
        w.placeAt(eye, yaw, true);
        w.applyTo(camera, 0);
        camera.up.set(0, 1, 0);
        // A walker sees wider than a viewport's lens (about a 24 mm lens); the lens comes back when the walk ends.
        play.fov = camera.fov;
        camera.fov = 45;   // about a 29 mm lens (62 looked down at one's feet in a wide window)
        camera.updateProjectionMatrix();
    }
    showHelp(o.help || (mode === 'walk'
        ? 'Walk: W A S D or the arrows to move · drag (or click, then move) the mouse to look · Space to jump · Shift to run · Esc to leave'
        : 'Interactive: the scene has the keyboard and the mouse · Esc to leave'));
    for (const f of playHooks) { try { f(true, mode); } catch (e) { note('error', `onPlay: ${e.message}`); } }
    renderer.domElement.focus();
    post({ type: 'play', on: true, mode });
}
function stopPlay(why, quiet) {
    if (!play) return;
    const was = play.mode;
    if (play.fov) { camera.fov = play.fov; camera.updateProjectionMatrix(); }
    play = null;
    keysDown.clear();
    if (document.pointerLockElement) { try { document.exitPointerLock(); } catch (e) { /* ok */ } }
    controls.enabled = true;
    // OrbitControls go on from where the walk ended: turning about a point ahead.
    const dir = camera.getWorldDirection(new THREE.Vector3());
    camera.up.set(0, 1, 0);
    controls.target.copy(camera.position).addScaledVector(dir, Math.max(2, bounds.getBoundingSphere(new THREE.Sphere()).radius * 0.2));
    controls.update();
    showHelp(null);
    for (const f of playHooks) { try { f(false, was); } catch (e) { note('error', `onPlay: ${e.message}`); } }
    if (!quiet) post({ type: 'play', on: false, mode: was, why });
}
function playStep(dt) {
    play.elapsed += dt;
    const w = play.walker;
    if (w) {
        // The model changed while walking: its triangles again, half a second after the last change, from where one stands.
        if (play.dirtySince && performance.now() - play.dirtySince > 500) {
            const eye = w.eye(), yaw = w.yaw, pitch = w.pitch;
            const { w: nw, ms } = makeWalker();
            nw.placeAt(eye, yaw, true); nw.pitch = pitch;
            play.walker = nw; play.built = ms; play.dirtySince = 0;
        }
        play.walker.step(dt, walkInput(), bounds.min.y);
        play.walker.applyTo(camera, dt);
    }
    return play.elapsed;
}
function playState() {
    const w = play && play.walker;
    return { on: !!play, mode: play ? play.mode : null, elapsed: play ? Math.round(play.elapsed * 100) / 100 : 0,
             eye: w ? w.eye().toArray().map((v) => Math.round(v * 1000) / 1000) : null,
             feet: w ? w.feet().toArray().map((v) => Math.round(v * 1000) / 1000) : null,
             yaw: w ? Math.round((w.yaw * 180) / Math.PI * 10) / 10 : null, onFloor: w ? w.onFloor : null,
             triangles: w ? w.triangles : 0, octreeMs: play ? play.built : 0, ground: w ? Math.round(bounds.min.y * 1000) / 1000 : null, pointerLocked: !!document.pointerLockElement,
             handlers: { keys: keyHooks.length, pointer: pointerHooks.length, play: playHooks.length } };
}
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
window.addEventListener('keydown', (e) => {
    if (!play) return;
    if (e.code === 'Escape') { e.preventDefault(); stopPlay('Esc'); return; }
    keysDown.add(e.code);
    for (const f of keyHooks) { try { f(e, true); } catch (err) { note('error', `onKey: ${err.message}`); } }
    if (!e.metaKey) e.preventDefault();
});
window.addEventListener('keyup', (e) => {
    if (!play) return;
    keysDown.delete(e.code);
    for (const f of keyHooks) { try { f(e, false); } catch (err) { note('error', `onKey: ${err.message}`); } }
});
window.addEventListener('blur', () => keysDown.clear());
let dragLook = null;
function pointerEvent(e) {
    if (!play) return;
    e.locked = !!document.pointerLockElement;
    for (const f of pointerHooks) { try { f(e); } catch (err) { note('error', `onPointer: ${err.message}`); } }
    const w = play.walker;
    if (!w) return;
    if (e.type === 'pointerdown') {
        dragLook = { x: e.clientX, y: e.clientY };
        // A click captures the pointer where the system lets the page (then moving the mouse looks round); else drag.
        if (!document.pointerLockElement && renderer.domElement.requestPointerLock) {
            try { const r = renderer.domElement.requestPointerLock(); if (r && r.catch) r.catch(() => {}); } catch (err) { /* drag instead */ }
        }
    } else if (e.type === 'pointerup') dragLook = null;
    else if (e.type === 'pointermove') {
        if (document.pointerLockElement) w.look(e.movementX * 0.0022, e.movementY * 0.0022);
        else if (dragLook) {
            w.look((e.clientX - dragLook.x) * 0.004, (e.clientY - dragLook.y) * 0.004);
            dragLook = { x: e.clientX, y: e.clientY };
        }
    }
}
for (const type of ['pointerdown', 'pointermove', 'pointerup', 'wheel']) renderer.domElement.addEventListener(type, pointerEvent);
document.addEventListener('pointerlockchange', () => { if (play) post({ type: 'pointer_lock', on: !!document.pointerLockElement }); });
renderer.domElement.tabIndex = 0;

// ---------------------------------------------------------------- presentation (card THREE-SHOW)
// Sophicfire sends one stop at a time (sfHost.showGo): the camera glides, cuts or fades to it, the caption comes in,
// something may move while it stays; then (autoplay) the page asks for the next. → Space Enter PageDown or a click: next;
// ← PageUp Backspace: back; Home: the first; Esc: the end. A stop "walk here" starts the walk once there (Enter or
// PageDown goes on, Esc ends the walk and stays). The caption and the fade are drawn into the picture, so videos have them.
let show = null;   // {player, stop, fade, captionAlpha, posted, walking, sunPath}
const overlay = { scene: new THREE.Scene(), cam: new THREE.OrthographicCamera(-1, 1, 1, -1, 0, 2), canvas: document.createElement('canvas'),
                  key: '', text: null, black: null };
{
    overlay.tex = new THREE.CanvasTexture(overlay.canvas);
    overlay.tex.colorSpace = THREE.SRGBColorSpace;
    const quad = new THREE.PlaneGeometry(2, 2);
    overlay.text = new THREE.Mesh(quad, new THREE.MeshBasicMaterial({ map: overlay.tex, transparent: true, depthTest: false, depthWrite: false, toneMapped: false }));
    overlay.black = new THREE.Mesh(quad, new THREE.MeshBasicMaterial({ color: 0x000000, transparent: true, opacity: 0, depthTest: false, depthWrite: false, toneMapped: false }));
    overlay.text.renderOrder = 1; overlay.black.renderOrder = 2;
    overlay.text.position.z = overlay.black.position.z = -1;
    overlay.scene.add(overlay.text, overlay.black);
}
const SHOW_FONT = '-apple-system, "PingFang SC", "Helvetica Neue", "Microsoft YaHei", sans-serif';
function wrapLines(ctx, text, width) {
    const out = [];
    for (const para of String(text).split('\n')) {
        let line = '';
        // CJK text breaks anywhere; other text at spaces
        const tokens = para.match(/[⺀-鿿豈-﫿＀-￯]|[^\s⺀-鿿豈-﫿＀-￯]+|\s+/g) || [''];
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
    const key = [w, h, s.title, s.caption, s.number, s.total].join('|');
    if (key === overlay.key) return;
    overlay.key = key;
    const c = overlay.canvas;
    if (c.width !== w || c.height !== h) {
        // a texture keeps the size it was first sent at: a new one for a new size
        c.width = w; c.height = h;
        overlay.tex.dispose();
        overlay.tex = new THREE.CanvasTexture(c);
        overlay.tex.colorSpace = THREE.SRGBColorSpace;
        overlay.text.material.map = overlay.tex;
        overlay.text.material.needsUpdate = true;
    }
    const ctx = c.getContext('2d');
    ctx.clearRect(0, 0, w, h);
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
        ctx.textBaseline = 'alphabetic';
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
    overlay.tex.needsUpdate = true;
}
function drawOverlay() {
    if (!show) return;
    const size = renderer.getDrawingBufferSize(new THREE.Vector2());
    paintCaption(size.x, size.y);
    overlay.text.material.opacity = show.captionAlpha;
    overlay.black.material.opacity = show.fade;
    overlay.black.visible = show.fade > 0.001;
    const keep = renderer.autoClear;
    renderer.autoClear = false;
    renderer.setRenderTarget(null);
    renderer.render(overlay.scene, overlay.cam);
    renderer.autoClear = keep;
}
function applyShowCamera(c) {
    camera.up.set(0, 1, 0);
    camera.position.fromArray(c.eye);
    target.fromArray(c.target);
    controls.target.copy(target);
    camera.lookAt(target);
    if (c.fov && Math.abs(camera.fov - c.fov) > 1e-6) { camera.fov = c.fov; camera.updateProjectionMatrix(); }
}
function showGo(s) {
    if (play) stopPlay('show', true);
    follow = false;
    parallel = false;
    controls.enabled = false;
    const from = { eye: camera.position.toArray(), target: controls.target.toArray(), fov: camera.fov };
    const stop = Object.assign({}, s);
    if (s.instant) stop.transition = 'cut';
    if (!stop.camera) stop.camera = from;   // a stop whose view is gone: the camera stays
    show = { player: createStopPlayer(from, stop), stop, fade: 0, captionAlpha: 0, posted: false, walking: false,
             sunPath: s.sunPath && s.sunPath.length ? s.sunPath : null };
    setSun(show.sunPath ? new THREE.Vector3().fromArray(show.sunPath[0]) : docSun);
    overlay.key = '';
    showHelp(null);
    renderer.domElement.focus();
    // still (a picture of the stop): as it looks once there, the caption in
    showStep(s.still ? (stop.transition === 'cut' ? 0 : (stop.glide ?? 2.5)) + 0.6 : 0);
    return showState();
}
function showStep(dt) {
    if (!show || show.walking) return;
    const st = show.player.step(dt);
    applyShowCamera(st.camera);
    show.fade = st.fade;
    show.captionAlpha = st.captionAlpha;
    show.phase = st.phase;
    if (show.sunPath && show.sunPath.length > 1 && st.phase !== 'move') setSun(new THREE.Vector3().fromArray(sunOn(show.sunPath, st.sunK)), st.sunK < 1);
    if (show.stop.walk && st.phase !== 'move' && !show.walking) {
        // walk here: from the view's eye, looking where it looks
        show.walking = true;
        const dir = camera.getWorldDirection(new THREE.Vector3());
        startPlay({ mode: 'walk', at: camera.position.toArray(), yaw: (Math.atan2(-dir.x, -dir.z) * 180) / Math.PI,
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
    setSun(docSun);
    showHelp(null);
    controls.enabled = true;
    controls.update();
}
function showState() {
    return show ? { on: true, number: show.stop.number, total: show.stop.total, phase: show.phase || 'move',
                    time: Math.round(show.player.time * 100) / 100, length: Math.round(show.player.length * 100) / 100,
                    walking: show.walking, sun: sun.toArray().map((v) => Math.round(v * 10000) / 10000), fade: Math.round(show.fade * 1000) / 1000, caption: show.captionAlpha,
                    camera: { eye: camera.position.toArray().map((v) => Math.round(v * 1000) / 1000),
                              target: controls.target.toArray().map((v) => Math.round(v * 1000) / 1000), fov: Math.round(camera.fov * 10) / 10 } }
                : { on: false };
}
function showKey(e) {
    if (!show) return;
    const go = (event) => { e.preventDefault(); e.stopImmediatePropagation(); post({ type: 'show', event, why: e.code }); };
    if (play) {
        // walking here: the walk has the keys, but Enter and PageDown go on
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
renderer.domElement.addEventListener('pointerdown', (e) => { if (show && !play && e.button === 0) post({ type: 'show', event: 'next', why: 'click' }); });
function setStopLayers(list) {
    const next = new Set((list || []).map(String));
    if ([...next].join('\n') === [...hiddenLayers].join('\n')) return false;
    hiddenLayers = next;
    for (const c of chunks) c.dirty = true;
    rebuildChunks();
    return true;
}
function setStopMaterials(list) {
    const key = JSON.stringify(list || []);
    if (key === (setStopMaterials.last || '[]')) return false;
    setStopMaterials.last = key;
    stopOverrides = [];
    (list || []).forEach(([match, name], i) => {
        const m = preset(String(name));
        if (!m) { note('warning', `the presentation: no ready material ${name}`); return; }
        if (!m.userData.keepSide) m.side = THREE.DoubleSide;
        m.shadowSide = THREE.FrontSide;
        stopOverrides.push({ test: matcherOf(String(match)), material: m, match: String(match), name: String(name), key: i + ':' + name });
    });
    regroupAll();
    return true;
}

// ---------------------------------------------------------------- physics (card THREE-PHYS)
// The model as rigid bodies (physics.js, Rapier). Objects that move are drawn by meshes of their own while it runs;
// fixed ones stay in the merged meshes. Tools by a click: take away, push, a wrecking ball, a blast; earthquake and wind
// for everything. Time runs on the frames' dt in fixed steps, so a video of it is the same every time.
let physBuilding = null;   // {done, total} while physics is being made (card PHYS-FAST)
let phys = null;   // {P, running, meshes: Map(id -> Object3D), balls: [mesh], tool, options, built}
let RAPIER_ = null;
// The bodies are in the model's own frame (metres, Y up, before the model's turn), drawn inside it.
const physGroup = new THREE.Group();
physGroup.name = 'physics bodies';
model.add(physGroup);
async function loadRapier() {
    if (!RAPIER_) {
        const m = await import('rapier');
        RAPIER_ = m.default || m;
        await RAPIER_.init();
    }
    return RAPIER_;
}
function matchList(spec) {
    if (spec === undefined || spec === null || spec === false) return null;
    const list = [].concat(spec).map((m) => (typeof m === 'number' ? { ids: [m] } : m));
    const tests = list.map((m) => matcherOf(m));
    return (info) => tests.some((t) => { try { return !!t(info); } catch (e) { return false; } });
}
async function startPhysics(o = {}) {
    const R = await loadRapier();
    if (phys) endPhysics();
    if (play) stopPlay('physics', true);
    if (show) endShow();
    follow = false;
    const t0 = performance.now();
    const P = createPhysics(THREE, R, { gravity: o.gravity, iterations: o.iterations });
    // Fixed: what o.fixed matches; with no o.fixed, what is named or on a layer like the ground (a site, a road ...).
    const fixed = o.fixed !== undefined ? matchList(o.fixed)
        : (info) => /\b(ground|terrain|site|topo\w*|landscape|road|street|plaza|pavement|lawn)\b/i.test(`${info.layer || ''} ${info.name || ''}`);
    // Left out: what o.ignore matches; with none, marks and areas drawn on the model (not things that stand).
    const only = matchList(o.only);
    const skip = o.ignore !== undefined ? matchList(o.ignore)
        : (info) => /\b(marks?|annotations?|dimensions?|floor areas?|areas?|text|labels?|guides?)\b/i.test(`${info.layer || ''}`);
    const r = bounds.getBoundingSphere(new THREE.Sphere()).radius;
    if (o.ground !== false) P.addGround(bounds.min.y, Math.max(50, r * 10));
    const meshes = new Map();
    const owned = new Set();
    let skippedBodies = 0;   // objects Rapier could not take (left out of the run, not the end of it)
    // Every object first: its triangles, whether it moves, its material.
    const entries = [];
    for (const [id, ob] of objects) {
        const parts = (ob.parts || []).filter((p) => shownPart(p));
        if (!parts.length) continue;
        const info = parts[0].info || { id };
        if (skip && skip(info)) continue;
        const dynamic = !(fixed && fixed(info)) && !(only && !only(info));
        let n = 0, ni = 0;
        for (const p of parts) { n += p.position.length; ni += p.index.length; }
        const pos = new Float32Array(n), idx = new Uint32Array(ni);
        let ov = 0, oi = 0;
        const box = new THREE.Box3();
        for (const p of parts) {
            pos.set(p.position, ov);
            const base = ov / 3;
            for (let k = 0; k < p.index.length; ++k) idx[oi + k] = p.index[k] + base;
            ov += p.position.length; oi += p.index.length;
        }
        for (let k = 0; k < pos.length; k += 3) box.expandByPoint(new THREE.Vector3(pos[k], pos[k + 1], pos[k + 2]));
        const words = [info.name, info.layer, info.archKind, groupInfo.get(groupOf(parts[0]))?.why, o.material].filter(Boolean).join(' ');
        const made = physMaterial(words);
        const density = (o.density && (o.density[info.layer] || o.density[info.name])) || made.density;
        entries.push({ id, parts, pos, index: idx, dynamic, density, glue: made.glue, box, key: info.layer || '' });
    }
    // Card PHYS-FAST: a big model (more than 800 objects, or o.fast) is cut into chunks by where its objects are, about
    // o.bodies of them (200), each one body whose objects keep their own shapes and move together; hulls and boxes only;
    // and what stands on the lowest level (its foundations, abutments, a ground floor's feet) is fixed unless o.fixed says.
    const fast = o.fast !== undefined ? !!o.fast : entries.length > 800;
    if (fast && o.fixed === undefined) {
        const foot = bounds.min.y + 0.1;
        for (const e of entries) if (e.dynamic && e.box.min.y <= foot) e.dynamic = false;
    }
    let clusters;
    if (!fast) clusters = entries.map((e) => [e]);
    else {
        const target = Math.max(20, o.bodies || 200);   // the bridge (7770 objects): 200 chunks about 30 ms a step, 400 about 40
        const keyOf = (e, s) => {
            const m = e.box.getCenter(new THREE.Vector3());
            return `${e.dynamic ? 1 : 0}|${Math.floor(m.x / s)}|${Math.floor(m.y / s)}|${Math.floor(m.z / s)}`;
        };
        const count = (s) => new Set(entries.map((e) => keyOf(e, s))).size;
        // the cell's size: the smallest that gives no more than target chunks
        let lo = 0.05, hi = Math.max(1, bounds.getSize(new THREE.Vector3()).length());
        for (let k = 0; k < 24; ++k) { const mid = Math.sqrt(lo * hi); if (count(mid) > target) lo = mid; else hi = mid; }
        const byKey = new Map();
        for (const e of entries) { const k = keyOf(e, hi); if (!byKey.has(k)) byKey.set(k, []); byKey.get(k).push(e); }
        clusters = [...byKey.values()];
    }
    physBuilding = { done: 0, total: entries.length };
    let lastYield = performance.now();
    for (const list of clusters) {
        const dynamic = list[0].dynamic;
        let b = null;
        try {
            b = list.length === 1 && !fast
                ? P.add(list[0].id, list[0].pos, list[0].index, { dynamic, density: list[0].density, glue: list[0].glue, friction: o.friction ?? 0.7 })
                : P.addGroup(list[0].id, list, { dynamic, friction: o.friction ?? 0.7, simple: fast, merge: fast && o.merge !== false });
        } catch (e) { skippedBodies += list.length; }
        physBuilding.done += list.length;
        // let the window draw and say how far it is (a big model takes seconds)
        if (performance.now() - lastYield > 100) { await new Promise((r) => setTimeout(r, 0)); lastYield = performance.now(); }
        if (!b || !dynamic) continue;
        // its own meshes, their triangles about the body's centre
        const g = new THREE.Group();
        g.userData.physId = b.id;
        for (const e of list) {
            if (!(b.members || [b.id]).includes(e.id)) continue;
            for (const p of e.parts) {
                const mat = materialFor(groupOf(p));
                // a textured material: its coordinates along the surface and the brick cells, as the merged meshes have
                const cells = wantsCells(mat);
                const q = (needsUv(mat) || cells) ? (mat.userData && mat.userData.ownUv && p.uv ? p : (p.unrolled || (p.unrolled = surfaceUv(p.position, p.normal, p.index)))) : p;
                const local = new Float32Array(q.position.length);
                for (let k = 0; k < q.position.length; k += 3) {
                    local[k] = q.position[k] - b.centre[0]; local[k + 1] = q.position[k + 1] - b.centre[1]; local[k + 2] = q.position[k + 2] - b.centre[2];
                }
                const geo = new THREE.BufferGeometry();
                geo.setAttribute('position', new THREE.BufferAttribute(local, 3));
                geo.setAttribute('normal', new THREE.BufferAttribute(new Float32Array(q.normal), 3));
                geo.setIndex(new THREE.BufferAttribute(q.index.length / 3 > 65535 ? new Uint32Array(q.index) : new Uint16Array(q.index), 1));
                if (q.uv) geo.setAttribute('uv', new THREE.BufferAttribute(new Float32Array(q.uv), 2));
                if (cells && q.uv) {
                    let y0 = Infinity, y1 = -Infinity;
                    for (let k = 1; k < q.position.length; k += 3) { y0 = Math.min(y0, q.position[k]); y1 = Math.max(y1, q.position[k]); }
                    const n = q.position.length / 3, cell = new Float32Array(n * 4), seed = objectSeed(e.id);
                    for (let k = 0; k < n; ++k) { cell[4 * k] = seed; cell[4 * k + 1] = q.position[3 * k + 1] - y0; cell[4 * k + 2] = y1 - y0; cell[4 * k + 3] = q.uv[2 * k]; }
                    geo.setAttribute('sfCell', new THREE.BufferAttribute(cell, 4));
                }
                const mesh = new THREE.Mesh(geo, mat);
                mesh.castShadow = castsShadow(mat); mesh.receiveShadow = true;
                mesh.userData.physId = b.id;
                g.add(mesh);
            }
            owned.add(e.id);
        }
        g.position.fromArray(b.centre);
        physGroup.add(g);
        meshes.set(b.id, g);
    }
    physBuilding = null;
    const overlaps = P.separateOverlaps();
    const joints = P.glue(o.glue ?? 1);
    if (fast && !o.iterations) P.world.numSolverIterations = 12;   // chunks are stiff already; 48 costs twice the time for nothing seen
    phys = { P, running: o.run !== false, meshes, balls: [], tool: o.tool || null, options: o, built: Math.round(performance.now() - t0), joints, overlaps, skipped: skippedBodies, fast };
    physOwned = owned;
    for (const c of chunks) c.dirty = true;
    rebuildChunks();
    post({ type: 'physics', on: true });
    return physState();
}
function syncPhysMeshes() {
    for (const [id, g] of phys.meshes) {
        const b = phys.P.bodies.get(id);
        if (!b) continue;
        const t = b.body.translation(), q = b.body.rotation();
        g.position.set(t.x, t.y, t.z);
        g.quaternion.set(q.x, q.y, q.z, q.w);
    }
    phys.P.extras.forEach((x, i) => {
        let m = phys.balls[i];
        if (!m) {
            m = new THREE.Mesh(new THREE.SphereGeometry(x.radius, 32, 16), new THREE.MeshStandardMaterial({ color: 0x2b2d31, metalness: 0.9, roughness: 0.35 }));
            m.castShadow = true;
            physGroup.add(m);
            phys.balls[i] = m;
        }
        const t = x.body.translation(), q = x.body.rotation();
        m.position.set(t.x, t.y, t.z); m.quaternion.set(q.x, q.y, q.z, q.w);
    });
}
function physStep(dt) {
    if (!phys) return;
    if (phys.running) phys.P.step(dt);
    syncPhysMeshes();
}
function endPhysics() {
    if (!phys) return;
    phys.P.free();
    for (const g of [...physGroup.children]) {
        physGroup.remove(g);
        g.traverse((m) => { if (m.geometry) m.geometry.dispose(); });
    }
    phys = null;
    physOwned = new Set();
    for (const c of chunks) c.dirty = true;
    rebuildChunks();
    post({ type: 'physics', on: false });
}
function physState() {
    if (!phys) return { on: false };
    return Object.assign({ on: true, running: phys.running, tool: phys.tool, buildMs: phys.built, glued: phys.joints, skipped: phys.skipped || 0, fast: !!phys.fast }, phys.P.stats());
}
// The object under a point of the window (client pixels): {id, point} or null.
function physPick(x, y) {
    const rect = renderer.domElement.getBoundingClientRect();
    const ndc = new THREE.Vector2(((x - rect.left) / rect.width) * 2 - 1, -((y - rect.top) / rect.height) * 2 + 1);
    const ray = new THREE.Raycaster();
    ray.setFromCamera(ndc, activeCamera());
    const hit = ray.intersectObjects(physGroup.children, true).find((h) => h.object.userData.physId !== undefined);
    if (hit) return { id: hit.object.userData.physId, point: model.worldToLocal(hit.point.clone()).toArray() };
    const any = ray.intersectObject(model, true)[0];
    return any ? { id: null, point: model.worldToLocal(any.point.clone()).toArray() } : null;
}
function physTool(tool, at, id, along) {
    if (!phys) return { done: false, why: 'physics is not on' };
    const P = phys.P;
    const cam = model.worldToLocal(activeCamera().position.clone());
    const dir = along ? new THREE.Vector3().fromArray(along).normalize() : new THREE.Vector3().fromArray(at).sub(cam).normalize();
    phys.running = true;
    if (tool === 'remove') {
        if (id === null || id === undefined || !P.bodies.has(id)) return { done: false, why: 'no moving object there' };
        P.remove(id);
        const g = phys.meshes.get(id);
        if (g) { physGroup.remove(g); phys.meshes.delete(id); }
        return { done: true, removed: id };
    }
    if (tool === 'push') return { done: P.push(id, at, dir.toArray(), 4), pushed: id };
    if (tool === 'ball') {
        // from the camera's side (or against `along`), level, at the point clicked
        const flat = new THREE.Vector3(dir.x, 0, dir.z);
        if (flat.lengthSq() < 1e-6) flat.set(1, 0, 0);
        flat.normalize();
        const from = new THREE.Vector3().fromArray(at).addScaledVector(flat, -Math.max(8, cam.distanceTo(new THREE.Vector3().fromArray(at)) * 0.5));
        from.y = Math.max(at[1], bounds.min.y + (phys.options.ballRadius || 0.6) + 0.05);
        const b = P.ball(from.toArray(), at, phys.options.ballRadius || 0.6, phys.options.ballSpeed || 18);
        return { done: true, ball: { from: from.toArray().map((x) => Math.round(x * 100) / 100), mass: Math.round(b.mass) } };
    }
    if (tool === 'blast') return { done: true, hit: P.blast(at, phys.options.blastRadius || 4, phys.options.blastSpeed || 12) };
    return { done: false, why: `no tool ${tool}` };
}
let physDown = null;
renderer.domElement.addEventListener('pointerdown', (e) => { if (phys && phys.tool && e.button === 0) physDown = { x: e.clientX, y: e.clientY }; });
renderer.domElement.addEventListener('pointerup', (e) => {
    if (!phys || !phys.tool || !physDown) return;
    const moved = Math.hypot(e.clientX - physDown.x, e.clientY - physDown.y);
    physDown = null;
    if (moved > 4) return;   // a drag turns the view
    const pick = physPick(e.clientX, e.clientY);
    if (!pick) return;
    const r = physTool(phys.tool, pick.point, pick.id);
    post({ type: 'physics_tool', tool: phys.tool, result: r });
});
// What moved, as matrices (16, column-major) from where each started to where it is, in the model's own frame
// (metres, Y up): for baking into the model.
function physMoved(min = 0.001) {
    if (!phys) return [];
    return phys.P.moved().filter((m) => m.moved > min || m.turn > 1e-3)
        .map((m) => ({ id: m.id, moved: Math.round(m.moved * 1000) / 1000, matrix: m.matrix }));
}

// ---------------------------------------------------------------- card SCENE-GEOM: forms the scene adds
// Meshes the scene's code adds that are not the model and not its staging (sf.stage, a sky, water, a shadow catcher, a
// flat ground much bigger than the model): forms the model does not have. Counted after the scene loads and when they
// change, told to Sophicfire, which offers to add them to the model. Ones added already (their key in the user text of
// an object in the model) are hidden here, so they are not there twice.
let sceneAdded = new Set();      // keys of scene forms the model has now (from Sophicfire)
let geomSignature = '';
let geomCheckedAt = 0;
function isStaging(o) {
    for (let x = o; x && x !== scene; x = x.parent) if (x.userData && x.userData.sfStage) return true;
    if (o.isSky || o.isWater || o.isPoints || o.isLine || o.isSprite) return true;
    const ms = Array.isArray(o.material) ? o.material : o.material ? [o.material] : [];
    if (ms.some((m) => m.isShadowMaterial || m.side === THREE.BackSide)) return true;
    const t = o.geometry && o.geometry.type;
    if (t === 'PlaneGeometry' || t === 'CircleGeometry') {   // a ground much bigger than the model
        const b = new THREE.Box3().setFromObject(o), size = b.getSize(new THREE.Vector3());
        if (Math.max(size.x, size.y, size.z) > 4 * Math.max(sf.radius, 1)) return true;
    }
    return false;
}
function formName(o) {
    if (o.name) return o.name;
    const t = o.geometry && o.geometry.type ? o.geometry.type.replace(/(Buffer)?Geometry$/, '') : '';
    return t && t !== 'Buffer' ? t : 'Object';
}
// The forms: [{key, name, node, instance}] — a named group is one form, an unnamed one its children, an instanced
// mesh one form per instance.
function sceneForms() {
    const out = [];
    const visit = (o, key) => {
        if (!o.visible || o === model || o === pivot || (physGroup && o === physGroup)) return;
        if (o.isMesh && !o.isInstancedMesh) { if (!isStaging(o)) out.push({ key, name: formName(o), node: o }); return; }
        if (o.isInstancedMesh) { if (!isStaging(o)) for (let k = 0; k < o.count; ++k) out.push({ key: `${key}#${k}`, name: formName(o), node: o, instance: k }); return; }
        if (o.userData && o.userData.sfStage) return;
        if (o.name && o.children.length) {
            let any = false;
            o.traverse((x) => { if (!any && x.visible && x.isMesh && !isStaging(x)) any = true; });
            if (any) out.push({ key, name: o.name, node: o });
            return;
        }
        o.children.forEach((c, i) => visit(c, `${key}/${i}`));
    };
    sceneObjects.forEach((o, i) => visit(o, `s${i}`));
    return out;
}
function hideAdded(forms) {
    let hidden = 0;
    for (const f of forms) {
        if (!sceneAdded.has(f.key)) continue;
        if (f.instance === undefined) { f.node.visible = false; ++hidden; }
        else {   // an instance: made very small where it is
            const m = new THREE.Matrix4(); f.node.getMatrixAt(f.instance, m);
            const pos = new THREE.Vector3(), q = new THREE.Quaternion(), sc = new THREE.Vector3();
            m.decompose(pos, q, sc);
            if (sc.lengthSq() > 1e-18) { f.node.setMatrixAt(f.instance, m.compose(pos, q, new THREE.Vector3(1e-9, 1e-9, 1e-9))); f.node.instanceMatrix.needsUpdate = true; f.node.userData.sfHidden = (f.node.userData.sfHidden || 0) + 1; }
            ++hidden;
        }
    }
    return hidden;
}
function sceneGeometry() {
    scene.updateMatrixWorld(true);
    const all = sceneForms();
    hideAdded(all);
    const forms = all.filter((f) => !sceneAdded.has(f.key));
    const names = new Map();
    for (const f of forms) names.set(f.name, (names.get(f.name) || 0) + 1);
    const list = [...names.entries()].sort((a, b) => b[1] - a[1]).map(([name, n]) => (n > 1 ? `${name} ×${n}` : name));
    const sizes = forms.slice(0, 40).map((f) => {
        const b = f.instance === undefined ? new THREE.Box3().setFromObject(f.node) : (() => {
            if (!f.node.geometry.boundingBox) f.node.geometry.computeBoundingBox();
            const m = new THREE.Matrix4(); f.node.getMatrixAt(f.instance, m);
            return f.node.geometry.boundingBox.clone().applyMatrix4(m).applyMatrix4(f.node.matrixWorld);
        })();
        const z = b.getSize(new THREE.Vector3());
        return { name: f.name, size: [z.x, z.z, z.y].map((v) => Math.round(v * 100) / 100) };
    });
    return { count: forms.length, added: sceneAdded.size, names: list, objects: sizes };
}
// Told to Sophicfire when it changes (after the scene loads, and looked at once a second).
function checkSceneGeometry(force) {
    const now = performance.now();
    if (!force && now - geomCheckedAt < 1000) return;
    geomCheckedAt = now;
    const g = sceneGeometry();
    const sig = `${g.count}|${g.names.join(',')}`;
    if (!force && sig === geomSignature) return;
    geomSignature = sig;
    post({ type: 'scene_geom', count: g.count, names: g.names, added: g.added });
}
// The forms as meshes for the model: each world-placed (metres, Y up), its name, colour (sRGB 0-255) and the library
// material it has (a preset's name), and its key.
function exportSceneGeometry() {
    scene.updateMatrixWorld(true);
    const forms = sceneForms().filter((f) => !sceneAdded.has(f.key));
    const out = [];
    let corners = 0;
    for (const f of forms) {
        const p = [], idx = [];
        let colour = null, material = '';
        const addMesh = (mesh, world) => {
            const g = mesh.geometry, pos = g && g.attributes.position;
            if (!pos) return;
            const base = p.length / 3, v = new THREE.Vector3();
            for (let i = 0; i < pos.count; ++i) { v.fromBufferAttribute(pos, i).applyMatrix4(world); p.push(+v.x.toFixed(6), +v.y.toFixed(6), +v.z.toFixed(6)); }
            const ix = g.index;
            const n = ix ? ix.count : pos.count;
            const flip = world.determinant() < 0;
            for (let i = 0; i + 2 < n; i += 3) {
                const a = ix ? ix.getX(i) : i, b = ix ? ix.getX(i + 1) : i + 1, c = ix ? ix.getX(i + 2) : i + 2;
                if (flip) idx.push(base + a, base + c, base + b); else idx.push(base + a, base + b, base + c);
            }
            const m = Array.isArray(mesh.material) ? mesh.material[0] : mesh.material;
            if (m && !colour && m.color) { const c = m.color.clone().convertLinearToSRGB(); colour = [Math.round(c.r * 255), Math.round(c.g * 255), Math.round(c.b * 255)]; }
            if (m && !material && m.name && presets[m.name.trim().toLowerCase()]) material = m.name.trim().toLowerCase();
        };
        if (f.instance !== undefined) {
            const m = new THREE.Matrix4(); f.node.getMatrixAt(f.instance, m);
            addMesh(f.node, new THREE.Matrix4().multiplyMatrices(f.node.matrixWorld, m));
        } else if (f.node.isMesh) addMesh(f.node, f.node.matrixWorld);
        else f.node.traverse((x) => { if (x.visible && x.isMesh && !x.isInstancedMesh && !isStaging(x)) addMesh(x, x.matrixWorld); });
        if (!idx.length) continue;
        corners += p.length / 3;
        if (corners > 3000000) break;
        out.push({ key: f.key, name: f.name, colour, material, p, i: idx });
    }
    return out;
}

function draw() {
    const cam = activeCamera();
    fitClipping();
    keepSkyRound(cam);
    glassPass(cam);
    // Card THREE-MAT3: a scene may draw itself (post-processing: Night's bloom), in pictures and videos too.
    if (renderHook) {
        try { renderHook(cam); drawOverlay(); return; } catch (e) { renderHook = null; note('error', `sf.onRender: ${e.message || e}`); }
    }
    renderer.render(scene, cam);
    drawOverlay();
}
let renderHook = null;

function loop() {
    requestAnimationFrame(loop);
    if (framing) return;
    const now = performance.now();
    const dt = Math.min((now - lastDraw) / 1000, 0.1);
    let t = ((now - clockStart) / 1000) % duration;
    lastDraw = now;
    if (play) t = playStep(dt);
    showStep(dt);
    physStep(dt);
    runFrame(t, dt);
    lastT = t;
    draw();
    if (!sceneError) checkSceneGeometry(false);
    if (firstModelFrame && !firstModelDrawn) {
        firstModelDrawn = now;
        post({ type: 'first_frame', ms: Math.round(now - startedAt), objects: objects.size, triangles: totalTriangles });
    }
    ++frames;
    if (now - fpsSince >= 1000) { fps = frames * 1000 / (now - fpsSince); frames = 0; fpsSince = now; }
}

async function idle(maxMs = 600000) {
    const t0 = performance.now();
    while ((liveBusy || loading.done < loading.total || imagesPending > 0) && performance.now() - t0 < maxMs) await new Promise((r) => setTimeout(r, 50));
}

// ---------------------------------------------------------------- what Sophicfire calls
window.sfHost = {
    async live() { await syncLive(); return { objects: objects.size, triangles: totalTriangles }; },
    camera(c) {
        if (follow || c.force) setCamera(c);
        else if (c.first) setCamera(keptCamera() || c);   // the page came up with Follow viewport off
        return true;
    },
    follow(on) { follow = !!on; return follow; },
    state(s) {
        if (s.sun) {
            docSun.fromArray(s.sun).normalize();
            if (!show || !show.sunPath) setSun(docSun);   // a stop with a sun of its own keeps it; this one comes after
        }
        if (s.views) { views.length = 0; for (const v of s.views) views.push(v); }
        // Card SCENE-GEOM: the scene's forms the model has now; when some went (an undo) the scene runs again to show them.
        if (s.sceneAdded) {
            const now = new Set(s.sceneAdded), gone = [...sceneAdded].some((k) => !now.has(k));
            sceneAdded = now;
            if (gone && sceneVersion) loadScene(sceneVersion); else { geomSignature = ''; checkSceneGeometry(true); }
        }
        return true;
    },
    view(name) {
        const v = views.find((x) => x.name.toLowerCase() === String(name).toLowerCase());
        if (!v) return false;
        setCamera(Object.assign({}, v, { force: true }));
        return true;
    },
    async scene(version) { sceneVersion = version; return await loadScene(version); },
    // Card SCENE-GEOM: the scene's forms the model does not have; their meshes to add; the keys the model has now.
    sceneGeometry() { return sceneGeometry(); },
    sceneGeometryExport() { return { forms: exportSceneGeometry() }; },
    sceneAdded(keys) { sceneAdded = new Set(keys || []); geomSignature = ''; checkSceneGeometry(true); return sceneGeometry(); },
    status() {
        return {
            fps: Math.round(fps * 10) / 10, objects: objects.size, triangles: totalTriangles, drawCalls: drawCallsNow(),
            renderer: PAGE_RENDERER, backend: BACKEND,
            loading: loading.done < loading.total ? loading : null, physicsBuilding: physBuilding, scene: sceneName, sceneError, duration,
            lastError, log: log.slice(-30), firstFrameMs: firstModelDrawn ? Math.round(firstModelDrawn - startedAt) : null,
            memory: performance.memory ? performance.memory.usedJSHeapSize : null, follow, parallel,
            size: [renderer.domElement.width, renderer.domElement.height],
            // The system pauses the page's frames while the window is off screen (another Space, minimised, covered).
            hidden: document.hidden,
            missingImages: [...missingImages], imagesLoading: imagesPending,
            sceneGeometry: sceneError ? null : sceneGeometry(),
        };
    },
    // Frames one by one (pictures, video): the live loop waits; time is set, onFrame runs, one frame is drawn and sent.
    async begin(w, h) {
        await idle();
        framing = { w, h };
        renderer.setPixelRatio(1);
        renderer.setSize(w, h, false);
        setAspect(w, h);
        return true;
    },
    frame(t, dt, mime, quality) {
        if (!framing) throw new Error('begin first');
        // While playing, a video goes on from where it is (the walker walks with the keys held), its own time.
        if (play) t = playStep(dt);
        showStep(dt);
        physStep(dt);
        runFrame(t, dt);
        draw();
        return renderer.domElement.toDataURL(mime || 'image/png', quality || 0.92);
    },
    end() {
        framing = null;
        renderer.setPixelRatio(window.devicePixelRatio);
        renderer.setSize(window.innerWidth, window.innerHeight);
        setAspect(window.innerWidth, window.innerHeight);
        lastDraw = performance.now();
        return true;
    },
    // One picture at w x h of the current moment.
    async picture(w, h) {
        await this.begin(w, h);
        try { return this.frame(lastT, 0, 'image/png'); } finally { this.end(); }
    },
    // Card THREE-MAT: the materials now: the groups (which rule chose each, how many objects, triangles, a few names and
    // layers, the material's values) and the layers.
    materials() {
        const groups = new Map(), unsure = new Map();
        for (const [id, o] of objects)
            for (const p of o.parts || []) {
                let g = groups.get(p.group);
                if (!g) groups.set(p.group, (g = { key: p.group, ids: new Set(), triangles: 0, examples: new Set(), layers: new Set(), whys: new Set() }));
                g.ids.add(id);
                g.triangles += p.index.length / 3;
                if (g.examples.size < 4 && p.info.name) g.examples.add(p.info.name);
                if (p.auto && p.group === p.auto.key && g.whys.size < 3) g.whys.add(p.auto.why);
                if (g.layers.size < 4) g.layers.add(p.info.layer);
                // 2026-12-24: a choice made only from what the part is (materials.js, guess): gathered by what was
                // chosen and what the guess went by, for the client to check before a final picture.
                if (p.auto && p.group === p.auto.key && p.auto.guess) {
                    const by = p.info.archKind && /building piece/.test(p.auto.why) ? `a ${p.info.archKind.replace('_', ' ')} with no material named`
                             : /in its name/.test(p.auto.why) ? 'a word in the name for what it is' : 'a word in the layer for what it is';
                    const k = p.auto.rule + '|' + by;
                    let u = unsure.get(k);
                    if (!u) unsure.set(k, (u = { material: ruleMaterial[p.auto.rule] || p.auto.rule, by, ids: new Set(), examples: new Set() }));
                    u.ids.add(id);
                    if (u.examples.size < 5) u.examples.add(p.info.name ? `${p.info.name}${p.info.layer ? ' (layer ' + p.info.layer + ')' : ''}` : `layer ${p.info.layer || '(none)'}`);
                }
            }
        const out = [];
        for (const g of groups.values()) {
            const gi = groupInfo.get(g.key) || {};
            const c = chunks.find((x) => x.key === g.key && x.mesh);
            const source = gi.rule === 'override' ? 'scene' : gi.rule === 'panel' ? 'panel' : gi.rule === 'colour' || !gi.rule ? 'colour' : 'automatic';
            out.push({ rule: gi.rule || 'colour', source, why: g.whys.size ? [...g.whys].join('; ') : gi.why || '', objects: g.ids.size, triangles: g.triangles, names: [...g.examples],
                       layers: [...g.layers], material: describeMaterial(c ? c.mesh.material : materialFor(g.key)),
                       ids: g.ids.size <= 12 ? [...g.ids] : undefined });
        }
        out.sort((a, b) => b.triangles - a.triangles);
        const guessed = [...unsure.values()].map((u) => ({ material: u.material, by: u.by, objects: u.ids.size, examples: [...u.examples],
                                                          ids: [...u.ids].slice(0, 40) })).sort((a, b) => b.objects - a.objects);
        return { auto: autoMaterials, overrides: overrides.map((o, i) => `#${i + 1} ${o.match}: ${o.material.type}${o.material.name ? ' "' + o.material.name + '"' : ''}`),
                 groups: out, guessed, layers: sf.layers, presets: Object.keys(presets), drawCalls: drawCallsNow(),
                 images: [...imageCache.entries()].map(([path, e]) => ({ path, state: e.state })), missingImages: [...missingImages],
                 environment: environmentInfo };
    },
    presets() { return Object.keys(presets); },
    // Card THREE-MAT2: what the page chose for these objects (the Materials panel's "Automatic: ..."): the rules, most
    // triangles first; objects with a panel material or a scene override are named by those.
    chosenFor(ids) {
        const count = new Map();
        for (const id of ids || []) {
            const o = objects.get(Number(id));
            for (const p of (o && o.parts) || []) {
                const gi = groupInfo.get(p.group) || {};
                const what = gi.rule === 'override' ? 'scene ' + (materialFor(p.group).name || materialFor(p.group).type)
                           : gi.rule === 'panel' ? (panelChoice(p.info) || {}).name
                           : p.auto && p.group === p.auto.key ? (ruleMaterial[p.auto.rule] || (p.auto.rule === 'tinted' ? 'tinted glass' : p.auto.rule === 'metal' ? 'metal' : p.auto.rule)) : 'its colour';
                count.set(what, (count.get(what) || 0) + p.index.length / 3);
            }
        }
        return [...count.entries()].sort((a, b) => b[1] - a[1]).map((e) => e[0]);
    },
    setDuration(s) { sf.duration = s; return duration; },
    // Card THREE-PLAY.
    play(o) { startPlay(o || {}); return playState(); },
    // Card THREE-SHOW: one stop ({camera, transition, glide, hold, title, caption, number, total, animate, auto, walk,
    // sunPath, instant}), the layers it hides and its ready materials; the end; where it is.
    showGo(s) { return showGo(s); },
    showLayers(list) { return setStopLayers(list); },
    showMaterials(list) { return setStopMaterials(list); },
    showEnd() { endShow(); setStopLayers([]); setStopMaterials([]); return true; },
    showState() { return showState(); },
    // Card THREE-PHYS: physics. physicsStart({fixed, only, ignore, glue, gravity, density: {layer: kg/m3}, tool, run});
    // physicsRun(seconds): that much time at once (fixed steps; the answer when done); physicsTool(tool, at, id).
    async physicsStart(o) { return await startPhysics(o || {}); },
    physicsSet(o) {
        if (!phys) return { on: false };
        if (o.running !== undefined) phys.running = !!o.running;
        if (o.tool !== undefined) phys.tool = o.tool || null;
        for (const k of ['ballRadius', 'ballSpeed', 'blastRadius', 'blastSpeed']) if (o[k] !== undefined) phys.options[k] = o[k];
        if (o.quake) phys.P.shake(o.quake.amplitude, o.quake.frequency, o.quake.seconds);
        if (o.wind) phys.P.blow(o.wind.direction || [1, 0, 0], o.wind.speed || 0);
        return physState();
    },
    physicsRun(seconds) {
        if (!phys) return { on: false };
        const t0 = performance.now();
        const n = Math.round(Math.min(Math.max(seconds, 0), 120) * 60);
        phys.P.runSteps(n);
        syncPhysMeshes();
        return Object.assign(physState(), { ranMs: Math.round(performance.now() - t0) });
    },
    physicsTool(tool, at, id, along) { const r = physTool(tool, at, id, along); syncPhysMeshes(); return Object.assign(physState(), { result: r }); },
    // An object's centre now (page metres), for a tool aimed at it.
    physicsCentre(id) { const b = phys && phys.P.bodies.get(id); if (!b) return null; const t = b.body.translation(); return [t.x, t.y, t.z]; },
    physicsPick(x, y) { return physPick(x, y); },
    physicsIds(match) { const t = matchList(match); return phys ? [...phys.P.bodies.values()].filter((b) => b.dynamic && t && t(objects.get(b.id)?.parts?.[0]?.info || { id: b.id })).map((b) => b.id) : []; },
    physicsMoved(min) { return physMoved(min); },
    physicsEnd() { endPhysics(); return { on: false }; },
    physicsState(check) { return check && phys ? Object.assign(physState(), { check: phys.P.contacts() }) : physState(); },
    // The page's camera now (metres, Y up): a presentation's "add the current view".
    cameraNow() {
        // walking, the camera looks its own way (OrbitControls' target is not kept up): a point ahead
        const dir = camera.getWorldDirection(new THREE.Vector3());
        const d = Math.max(2, camera.position.distanceTo(controls.target));
        const t = play ? camera.position.clone().addScaledVector(dir, d) : controls.target;
        return { eye: camera.position.toArray(), target: t.toArray(), up: [0, 1, 0], fov: camera.fov, parallel, height: orthoHeight };
    },
    stop() { stopPlay('host'); return playState(); },
    playState() { return playState(); },
    // The walker moved by `seconds` with these keys held ('forward', 'back', 'left', 'right', 'run', 'jump'), in fixed
    // steps (the same every time): for AI and tests. Turning first: `turn` degrees to the left.
    walkFor(seconds, keys, turn) {
        if (!play || !play.walker) return { error: 'not walking (render_window op=play first)' };
        const w = play.walker, before = w.feet().toArray();
        if (turn) w.yaw += (turn * Math.PI) / 180;
        const input = {};
        for (const k of keys || []) input[k] = true;
        const n = Math.round(Math.max(0, Math.min(seconds || 0, 120)) * 60);
        // the scene's time goes on with it (a game scores on the way)
        for (let i = 0; i < n; ++i) { w.step(1 / 60, input, bounds.min.y); play.elapsed += 1 / 60; w.applyTo(camera, 0); runFrame(play.elapsed, 1 / 60); }
        w.applyTo(activeCamera(), 0);
        return Object.assign(playState(), { before });
    },
    duration() { return duration; },
};

requestAnimationFrame(loop);
post({ type: 'ready' });
