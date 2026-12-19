// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card ENV: where an environment's frame time goes. A scene that exports
//   export const measure = { views: [ { name, eye: [x, y, z], target: [x, y, z] } ], width, height, frames }
// (eye and target in metres from the building's place on the site, the page's frame: Y up, the sea toward +z) is
// measured once it is built: for each view, frames drawn back to back (at most two in flight), then
//   wall  the time a frame takes (ms; what decides the frame rate when the GPU or the CPU is the limit)
//   cpu   the time the page's own code takes for a frame (ms)
//   gpu   the GPU's time from the first pass's start to the last one's end (ms), when the GPU can time its passes
//   passes  each pass's share of the GPU time, the costliest first (a pass's time since the one before it ended:
//           Apple's GPUs overlap passes, as Tidewater's own Bench charges them)
// With parts: true (or the names of some PARTS below) each part is also switched off in turn, the whole picture
// measured before and after it (a GPU that warms up slows down), rounds times; without[part] then gives what the
// frame saves without it: { wall, cpu, gpu, draws, triangles } and spread, the rounds' gpu savings. The savings don't
// add up to the frame: parts overlap (the plants' shadows are in both plants and shadows).
// The result is in the window's status (environment.measured). The page draws as usual afterwards.

import { GPU } from '/app/tidewater/src/engine/gpu/GPU.js';

const MAX = 512;

// A part of the frame and how it is switched off: returns what puts it back.
const all = (...undo) => () => undo.reverse().forEach((f) => f());
const hide = (...objects) => all(...objects.filter(Boolean).map((o) => { const v = o.visible; o.visible = false; return () => { o.visible = v; }; }));
const still = (o, ...names) => {
    if (!o) return () => {};
    const own = names.map((n) => Object.getOwnPropertyDescriptor(o, n));
    for (const n of names) o[n] = () => {};   // over the class's method, or the object's own
    return () => names.forEach((n, i) => { if (own[i]) Object.defineProperty(o, n, own[i]); else delete o[n]; });
};
const set = (o, k, v) => { const was = o[k]; o[k] = v; return () => { o[k] = was; }; };
const castOff = (root) => {
    const was = [];
    root.traverse((o) => { if (o.castShadow) { was.push(o); o.castShadow = false; } });
    return () => { for (const o of was) o.castShadow = true; };
};
const plantMaterials = (app) => [...app.vegetation.materials, app.vegetation.grass.material];
const waves = (app) => all(still(app.fft, 'update'), still(app.seaDetail, 'update'));
export const PARTS = {
    plants: (app) => app.vegetation && hide(app.vegetation.group),
    trees: (app) => app.vegetation && hide(...app.vegetation.types.flatMap((t) => t.meshes)),
    grass: (app) => app.vegetation && hide(...app.vegetation.grass.meshes),
    model: (app) => hide(app.modelTurn),
    terrain: (app) => hide(app.terrain.mesh),
    sea: (app) => all(hide(app.ocean, app.breakers && app.breakers.mesh, app.spray.mesh), set(app, 'seaOn', false), waves(app),
        still(app.refraction, 'render'), still(app.underwaterLighting, 'update')),
    waveSimulation: waves,
    shoreAndCaustics: (app) => all(still(app.caustics, 'update'), still(app.shoreSim, 'update'), still(app.underwaterLighting, 'update')),
    refraction: (app) => still(app.refraction, 'render'),
    shadows: (app) => still(app.shadows, 'render'),
    plantShadows: (app) => app.vegetation && castOff(app.vegetation.group),
    modelShadows: (app) => castOff(app.modelTurn),
    clouds: (app) => app.clouds && still(app.clouds, 'update'),
    haze: (app) => app.post.haze && still(app.post.haze, 'render'),
    ambientOcclusion: (app) => all(still(app.post.aoPass, 'render'), still(app.post._aoBlurXPass, 'render'), still(app.post._aoBlurYPass, 'render')),
    motionBlur: (app) => still(app.post.motionBlur, 'compute'),
    // not a part: the picture at 0.6 of its size each way, what the area costs
    resolution: (app) => { const was = app.scaleNow; app._applyScale(0.6); return () => app._applyScale(was); },
    bloom: (app) => set(app.post, '_bloomPasses', []),
};
// Only when named: the model drawn object by object, as before its meshes were put together (Batches.js): less than
// nothing saved is what putting them together saves.
const NAMED = {
    // the sea worked out in full each frame, seen or not, as before: less than nothing saved is what leaving out saves
    seaInFull: (app) => all(set(app, 'seaAll', true), set(app.underwaterLighting, 'skipDry', false), set(app.waterMaterial, 'writesOver', false)),
    // the plants drawn as before: every tree card lit in full, even where dropped or hidden, every blade of grass worked out
    plantsInFull: (app) => app.vegetation && all(...plantMaterials(app).flatMap((m) => ['stopsDropped', 'depthFirst', 'skipsAbsent', 'shadowOneTap'].map((k) => set(m, k, false)))),
    plantsNoDepthFirst: (app) => app.vegetation && all(...plantMaterials(app).map((m) => set(m, 'depthFirst', false))),
    plantsNoSkip: (app) => app.vegetation && all(...plantMaterials(app).map((m) => set(m, 'skipsAbsent', false))),
    canopyDepthFirst: (app) => app.vegetation && all(...plantMaterials(app).filter((m) => m.name === 'veg-canopy').map((m) => set(m, 'depthFirst', true))),
    plantsFullShadow: (app) => app.vegetation && all(...plantMaterials(app).map((m) => set(m, 'shadowOneTap', false))),
    nearTrees: (app) => app.vegetation && hide(...app.vegetation.canopy.near.meshes),
    farTrees: (app) => app.vegetation && hide(...app.vegetation.canopy.far.meshes),
    lowPlants: (app) => app.vegetation && hide(...app.vegetation.types.filter((t) => t !== app.vegetation.canopy).flatMap((t) => t.meshes)),
    // the same shapes without the lighting: what lighting the plants' pixels costs
    plantsUnlit: (app) => app.vegetation && all(...plantMaterials(app).map((m) => set(m, 'lit', false)), ...plantMaterials(app).map((m) => { m.version++; return () => { m.version++; }; })),
    plantsNoSkipTrees: (app) => app.vegetation && all(...app.vegetation.materials.map((m) => set(m, 'skipsAbsent', false))),
    grassNoSkip: (app) => app.vegetation && set(app.vegetation.grass.material, 'skipsAbsent', false),
    modelOneByOne: (app) => app.modelBatches && app.modelBatches.oneByOne(),
};

export async function measureFrames(app, { setView, setSize, endSize }, { views = [], width = 1920, height = 1080, warm = 60, frames = 90, top = 16, parts = null, rounds = 2 } = {}) {
    const timed = GPU.hasTimestamp;
    const d = GPU.device;
    let querySet = null, resolve = null, ring = [];
    if (timed) {
        querySet = d.createQuerySet({ type: 'timestamp', count: MAX * 2 });
        resolve = d.createBuffer({ size: MAX * 16, usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC });
        ring = Array.from({ length: 6 }, () => ({ buffer: d.createBuffer({ size: MAX * 16, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST }), busy: false }));
    }
    let draws = 0, triangles = 0;
    let capture = false, labels = [], results = [];
    const proto = GPUCommandEncoder.prototype;
    const rp = proto.beginRenderPass, cp = proto.beginComputePass;
    const tag = (desc, kind) => {
        if (!timed || !capture || labels.length >= MAX || (desc && desc.timestampWrites)) return desc;
        const i = labels.length;
        labels.push((desc && desc.label) || kind);
        return { ...(desc || {}), timestampWrites: { querySet, beginningOfPassWriteIndex: i * 2, endOfPassWriteIndex: i * 2 + 1 } };
    };
    proto.beginRenderPass = function (desc) { return rp.call(this, tag(desc, 'render')); };
    proto.beginComputePass = function (desc) { return cp.call(this, tag(desc, 'compute')); };
    const submit = GPU.submit;
    GPU.submit = function () {
        if (capture && labels.length && GPU.encoder) {
            const n = labels.length, names = labels;
            labels = [];
            const slot = ring.find((s) => !s.busy);
            if (slot) {
                slot.busy = true;
                GPU.encoder.resolveQuerySet(querySet, 0, n * 2, resolve, 0);
                GPU.encoder.copyBufferToBuffer(resolve, 0, slot.buffer, 0, n * 16);
                GPU.onSubmit(null, () => {
                    slot.buffer.mapAsync(GPUMapMode.READ).then(() => {
                        const t = new BigInt64Array(slot.buffer.getMappedRange().slice(0, n * 16));
                        slot.buffer.unmap();
                        slot.busy = false;
                        results.push(frameResult(names, t));
                    }).catch(() => { slot.busy = false; });
                });
            }
        }
        return submit.call(GPU);
    };

    const e = app.engine;
    e.stop();
    const out = { timed, size: [width, height], views: {} };
    try {
        setSize(width, height);
        for (const v of views) {
            setView(v);
            const r = await sample(warm, frames);
            out.views[v.name || Object.keys(out.views).length] = r;
            if (parts) r.without = await withoutParts(Array.isArray(parts) ? parts : Object.keys(PARTS));
        }
    } finally {
        capture = false;
        proto.beginRenderPass = rp;
        proto.beginComputePass = cp;
        GPU.submit = submit;
        endSize();
        e.start((dt) => app.frame(dt));
    }
    return out;

    async function sample(warm, frames) {
        await run(warm);
        results = [];
        capture = true;
        let cpu = 0;
        draws = triangles = 0;
        const t0 = performance.now();
        cpu = await run(frames);
        const wall = (performance.now() - t0) / frames;
        capture = false;
        await GPU.queue.onSubmittedWorkDone();
        await new Promise((r) => setTimeout(r, 50));
        const r = { wall: round(wall), cpu: round(cpu / frames) };
        if (results.length) {
            const gpus = results.map((x) => x.gpu).sort((a, b) => a - b);
            r.gpu = round(gpus[Math.floor(gpus.length / 2)]);
            r.gpuFrames = results.length;
            const sum = new Map();
            for (const x of results) for (const [k, ms] of x.passes) sum.set(k, (sum.get(k) || 0) + ms);
            r.passes = [...sum].map(([k, ms]) => [k, round(ms / results.length)]).sort((a, b) => b[1] - a[1]).slice(0, top);
        }
        r.draws = Math.round(draws / frames);
        r.triangles = Math.round(triangles / frames);
        return r;
    }

    async function withoutParts(names) {
        const KEYS = ['wall', 'cpu', 'gpu', 'draws', 'triangles'];
        const saved = {};
        for (let k = 0; k < rounds; k++) {
            let before = await sample(30, 45);
            for (const n of names) {
                const part = PARTS[n] || NAMED[n];
                const undo = part && part(app);
                if (!undo) continue;
                let off;
                try { off = await sample(30, 45); } finally { undo(); }
                const after = await sample(30, 45);
                const d = {};
                for (const q of KEYS) d[q] = (before[q] + after[q]) / 2 - off[q];
                (saved[n] || (saved[n] = [])).push(d);
                before = after;
            }
        }
        const res = {};
        for (const [n, ds] of Object.entries(saved)) {
            res[n] = { spread: ds.map((d) => round(d.gpu)) };
            for (const q of KEYS) res[n][q] = round(ds.reduce((t, d) => t + d[q], 0) / ds.length);
        }
        return res;
    }

    // n frames back to back, at most two in flight; the page's own time summed
    async function run(n) {
        let pending = null, cpu = 0;
        for (let i = 0; i < n; i++) {
            const t = performance.now();
            app.frame(1 / 60);
            cpu += performance.now() - t;
            const st = app.engine.meshRenderer.stats;
            draws += st.draws;
            triangles += st.triangles;
            const done = GPU.queue.onSubmittedWorkDone();
            if (pending) await pending;
            pending = done;
        }
        await pending;
        return cpu;
    }
}

function frameResult(names, t) {
    const order = [];
    let first = null, last = null;
    for (let i = 0; i < names.length; i++) {
        const a = t[i * 2], b = t[i * 2 + 1];
        if (b > 0n && b >= a) {
            order.push({ i, a, b });
            if (first === null || a < first) first = a;
            if (last === null || b > last) last = b;
        }
    }
    const passes = new Map();
    if (first === null) return { gpu: 0, passes };
    order.sort((x, y) => (x.b < y.b ? -1 : x.b > y.b ? 1 : 0));
    let prev = null;
    for (const o of order) {
        const start = prev !== null && prev > o.a ? prev : o.a;
        // the same pass recorded under a numbered label counts as one
        const name = String(names[o.i]).replace(/\d+$/, '#');
        passes.set(name, (passes.get(name) || 0) + Number(o.b - start) / 1e6);
        prev = o.b;
    }
    return { gpu: Number(last - first) / 1e6, passes };
}

const round = (x) => Math.round(x * 100) / 100;
