// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-PHYS (docs/commands/render_window.md): the model as rigid bodies in Rapier (third_party/rapier, Apache-2.0).
// Each object one body: its convex hull, or a convex decomposition when the hull is much bigger than the object (an L,
// a U); its mass from its volume and a density by what it is made of. Objects that touch are glued with fixed joints
// that break when they are strained (the gap at the joint or its turn grows past what the glue takes), so a building
// stands until a column is taken away and then comes down. Tools: take an object away, push, a blast, a wrecking ball,
// an earthquake (the ground and everything fixed to it shaken), wind. Fixed steps of 1/60 s: the same every time.
// Written here; nothing of the page in it (runtime.js gives it the objects and draws the bodies).

// What a thing is made of, by the words of its name and layer: its density (kg/m3) and how strongly it holds to what it
// touches (the glue's strength, Pa: a weld, cast concrete, mortar, a glued pane ...). Rough on purpose.
export const BETWEEN = 0.3;   // the glue between two objects, of a material's strength (above)
export const MATERIALS = [
    [/steel|iron|metal|stainless|corten|zinc|copper|brass|bronze|titanium|galvan|member/i, 7850, 2e7],
    [/alumin/i, 2700, 1e7],
    [/glass|glazing|curtain|window|pane/i, 2500, 1e6],
    [/concrete|slab|column|beam|core|foundation|stair|wall|floor|roof|balcon|parapet/i, 2400, 3e6],
    [/stone|granite|marble|travertine|limestone/i, 2600, 5e5],
    [/brick|masonry|block|tile/i, 1900, 3e5],
    [/wood|timber|oak|pine|clt|bamboo|plywood/i, 600, 1e6],
    [/plaster|gypsum|board|partition/i, 1100, 3e5],
    [/plastic|etfe|ptfe|membrane|fabric|rubber/i, 1100, 3e5],
];
export function materialFor(words) {
    const w = String(words || '');
    for (const [re, density, glue] of MATERIALS) if (re.test(w)) return { density, glue };
    return { density: 1800, glue: 3e6 };
}
export function densityFor(words) { return materialFor(words).density; }

// The volume and its centre of a closed triangle mesh (signed tetrahedra from a point `o`); `closed` false when the
// volume depends on that point (an open mesh: a sheet).
export function meshVolume(pos, index, o = [0, 0, 0]) {
    let v = 0, cx = 0, cy = 0, cz = 0;
    const n = index ? index.length : pos.length / 3;
    for (let i = 0; i + 2 < n; i += 3) {
        const a = 3 * (index ? index[i] : i), b = 3 * (index ? index[i + 1] : i + 1), c = 3 * (index ? index[i + 2] : i + 2);
        const ax = pos[a] - o[0], ay = pos[a + 1] - o[1], az = pos[a + 2] - o[2], bx = pos[b] - o[0], by = pos[b + 1] - o[1], bz = pos[b + 2] - o[2];
        const qx = pos[c] - o[0], qy = pos[c + 1] - o[1], qz = pos[c + 2] - o[2];
        const d = (ax * (by * qz - bz * qy) - ay * (bx * qz - bz * qx) + az * (bx * qy - by * qx)) / 6;
        v += d; cx += d * (ax + bx + qx) / 4; cy += d * (ay + by + qy) / 4; cz += d * (az + bz + qz) / 4;
    }
    return Math.abs(v) > 1e-12 ? { volume: Math.abs(v), signed: v, centre: [cx / v + o[0], cy / v + o[1], cz / v + o[2]] } : { volume: 0, signed: 0, centre: null };
}
export function closedVolume(pos, index) {
    const a = meshVolume(pos, index);
    let lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
    for (let i = 0; i < pos.length; i += 3) for (let k = 0; k < 3; ++k) { lo[k] = Math.min(lo[k], pos[i + k]); hi[k] = Math.max(hi[k], pos[i + k]); }
    const far = [2 * hi[0] - lo[0] + 1, 2 * hi[1] - lo[1] + 1, 2 * hi[2] - lo[2] + 1];
    const b = meshVolume(pos, index, far);
    const size = Math.max(Math.abs(a.signed), Math.abs(b.signed), 1e-12);
    a.closed = a.volume > 0 && Math.abs(a.signed - b.signed) < 1e-3 * size;
    return a;
}

export function createPhysics(THREE, RAPIER, o = {}) {
    const world = new RAPIER.World({ x: 0, y: -(o.gravity ?? 9.81), z: 0 });
    const DT = 1 / 60;
    world.timestep = DT;
    world.numSolverIterations = o.iterations || 8;   // 16 once there are joints (glue): with 8 heavy slabs sag off their columns
    const bodies = new Map();   // id -> {id, body, dynamic, centre: [x,y,z], box: Box3 (world, at the start), mass, volume}
    let joints = [];            // {joint, a, b, la: [x,y,z], lb, strength}
    let broken = 0, time = 0, acc = 0, steps = 0, stepMs = 0;
    const ground = { body: null, y: 0 };
    let quake = null, wind = null;
    const extras = [];          // wrecking balls: {body, radius}

    // An object: its triangles in world metres (Y up). dynamic false: it stays where it is (fixed).
    // A sheet (a surface with no inside: glass, a roof skin, a floor area): its mass from its area and this thickness.
    const SHEET = o.sheetThickness || 0.03;
    function meshArea(pos, index) {
        let a = 0;
        const n = index ? index.length : pos.length / 3;
        for (let i = 0; i + 2 < n; i += 3) {
            const p = 3 * (index ? index[i] : i), q = 3 * (index ? index[i + 1] : i + 1), r = 3 * (index ? index[i + 2] : i + 2);
            const ux = pos[q] - pos[p], uy = pos[q + 1] - pos[p + 1], uz = pos[q + 2] - pos[p + 2];
            const vx = pos[r] - pos[p], vy = pos[r + 1] - pos[p + 1], vz = pos[r + 2] - pos[p + 2];
            a += 0.5 * Math.hypot(uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx);
        }
        return a;
    }
    function add(id, pos, index, { dynamic = true, density = 1800, friction = 0.7, glue = 3e6 } = {}) {
        return addGroup(id, [{ id, pos, index, density, glue }], { dynamic, friction });
    }
    // Several objects as one body (a big model's chunk, card PHYS-FAST): each keeps a collider of its own shape and mass,
    // the body moves them together. items: [{id, pos, index, density, glue}]; simple: hulls and boxes only (no convex
    // parts: much quicker to make, a bent object a little fatter).
    // merge: one hull for the items of each key (it.key: their layer) instead of one each: a big model's chunk then has a
    // few colliders, not hundreds (each pair of colliders that touch costs every step).
    function addGroup(id, items, { dynamic = true, friction = 0.7, simple = false, merge = false } = {}) {
        const parts = [];
        const all = new THREE.Box3();
        for (const it of items) {
            const pos = it.pos, n = pos.length / 3;
            if (n < 3) continue;
            let finite = true;
            for (let i = 0; i < pos.length; i++) if (!Number.isFinite(pos[i])) { finite = false; break; }   // a broken mesh: left out, not the whole run
            if (!finite) continue;
            const mv = closedVolume(pos, it.index);
            if (!mv.closed) { mv.volume = 0; mv.centre = null; }
            const box = new THREE.Box3();
            for (let i = 0; i < pos.length; i += 3) box.expandByPoint(new THREE.Vector3(pos[i], pos[i + 1], pos[i + 2]));
            all.union(box);
            parts.push({ it, mv, box });
        }
        if (!parts.length) return null;
        let c;
        if (parts.length === 1) {
            const { mv, box } = parts[0];
            c = mv.centre && box.containsPoint(new THREE.Vector3(...mv.centre)) ? mv.centre : box.getCenter(new THREE.Vector3()).toArray();
        } else c = all.getCenter(new THREE.Vector3()).toArray();
        const desc = (dynamic ? RAPIER.RigidBodyDesc.dynamic() : RAPIER.RigidBodyDesc.fixed()).setTranslation(c[0], c[1], c[2]);
        if (dynamic) desc.setCanSleep(true);
        const body = world.createRigidBody(desc);
        const finish = (d) => d.setFriction(friction).setRestitution(0.05);
        // Rapier's convexHull and convexDecomposition always give a desc; a hull it cannot build (points on one line,
        // all in one point) throws in createCollider ('expected instance of p'): such an object gets the box below.
        const tryCollider = (d) => { try { return world.createCollider(d, body); } catch (e) { return null; } };
        const colliders = [];
        let shape = 'hull', sheets = 0, volume = 0, meshVolume = 0, glueMin = Infinity;
        if (merge && parts.length > 1) {
            const byKey = new Map();
            for (const x of parts) { const k = x.it.key ?? ''; if (!byKey.has(k)) byKey.set(k, []); byKey.get(k).push(x); }
            for (const list of byKey.values()) {
                let n = 0, mass = 0;
                const kb = new THREE.Box3();
                for (const { it, mv, box } of list) {
                    n += it.pos.length;
                    kb.union(box);
                    const v = mv.volume > 0 ? mv.volume : meshArea(it.pos, it.index) * SHEET;
                    if (!(mv.volume > 0)) ++sheets;
                    mass += (it.density || 1800) * v;
                    volume += v; meshVolume += mv.volume;
                    glueMin = Math.min(glueMin, it.glue || 3e6);
                }
                const local = new Float32Array(n);
                let o = 0;
                for (const { it } of list) {
                    const pos = it.pos;
                    for (let i = 0; i < pos.length; i += 3) { local[o++] = pos[i] - c[0]; local[o++] = pos[i + 1] - c[1]; local[o++] = pos[i + 2] - c[2]; }
                }
                let col = tryCollider(finish(RAPIER.ColliderDesc.convexHull(local)));
                if (col && !(col.volume() > 1e-9)) { world.removeCollider(col, false); col = null; }
                if (!col) {
                    const sz = kb.getSize(new THREE.Vector3()), m = kb.getCenter(new THREE.Vector3());
                    col = tryCollider(finish(RAPIER.ColliderDesc.cuboid(Math.max(sz.x / 2, 0.005), Math.max(sz.y / 2, 0.005), Math.max(sz.z / 2, 0.005)))
                        .setTranslation(m.x - c[0], m.y - c[1], m.z - c[2]));
                }
                if (!col) continue;
                if (dynamic) col.setDensity(col.volume() > 0 ? mass / col.volume() : 1800);
                colliders.push(col);
            }
        }
        for (const { it, mv, box } of merge && parts.length > 1 ? [] : parts) {
            const pos = it.pos, index = it.index, density = it.density || 1800;
            const local = new Float32Array(pos.length);
            for (let i = 0; i < pos.length; i += 3) { local[i] = pos[i] - c[0]; local[i + 1] = pos[i + 1] - c[1]; local[i + 2] = pos[i + 2] - c[2]; }
            let mine = [], kind = 'hull', sheet = false;
            let col = tryCollider(finish(RAPIER.ColliderDesc.convexHull(local)).setDensity(density));
            if (col && !(col.volume() > 1e-9)) { world.removeCollider(col, false); col = null; }
            if (col) {
                mine.push(col);
                const hullVolume = col.volume();
                sheet = !(mv.volume > 0.02 * hullVolume);
                // much bigger than the object (an L, a U, a ring, a bent sheet): convex parts instead
                const tris = index ? index.length / 3 : 0;
                if (!simple && dynamic && (sheet || hullVolume > 1.4 * mv.volume) && tris >= 4 && tris < 20000) {
                    const idx = index instanceof Uint32Array ? index : new Uint32Array(index);
                    const dec = RAPIER.ColliderDesc.convexDecomposition(local, idx, { maxConvexHulls: sheet ? 24 : 12, resolution: sheet ? 64 : 48 });
                    const pc = dec ? tryCollider(finish(dec).setDensity(density)) : null;
                    if (pc) { world.removeCollider(col, false); mine = [pc]; kind = 'parts'; }
                }
            } else {
                // flat (one plane) or a line: a thin box round it
                sheet = true;
                const s = box.getSize(new THREE.Vector3()), m = box.getCenter(new THREE.Vector3());
                const bc = tryCollider(finish(RAPIER.ColliderDesc.cuboid(Math.max(s.x / 2, 0.005), Math.max(s.y / 2, 0.005), Math.max(s.z / 2, 0.005)))
                    .setTranslation(m.x - c[0], m.y - c[1], m.z - c[2]).setDensity(density));
                if (bc) mine.push(bc);
                kind = 'box';
            }
            if (!mine.length) continue;
            const v = sheet ? meshArea(pos, index) * SHEET : mv.volume;
            if (dynamic) {
                // the mass the object has (its volume, or a sheet's area x thickness), whatever its colliders' volume
                const total = mine.reduce((t, x) => t + x.volume(), 0);
                for (const x of mine) x.setDensity(total > 0 ? (density * v) / total : density);
            }
            colliders.push(...mine);
            if (parts.length === 1) shape = kind;
            if (sheet) ++sheets;
            volume += v; meshVolume += mv.volume;
            glueMin = Math.min(glueMin, it.glue || 3e6);
        }
        if (!colliders.length) { world.removeRigidBody(body); return null; }
        if (parts.length > 1) shape = 'group';
        const b = { shape, sheet: sheets === parts.length, meshVolume, id, body, dynamic, centre: c, box: all, colliders, volume, glue: glueMin,
                    members: parts.map((x) => x.it.id) };
        b.mass = dynamic ? body.mass() : 0;
        bodies.set(id, b);
        return b;
    }

    // Objects that overlap where they start (a wall into a slab, glass in its frame): they do not push each other
    // apart (that would blow the model up); they still hold by their glue and hit everything else.
    const ignored = new Set();
    const pairKey = (h1, h2) => (h1 < h2 ? `${h1}|${h2}` : `${h2}|${h1}`);
    // (Rapier calls the hooks only when the step is given an event queue too)
    const events = new RAPIER.EventQueue(true);
    const hooks = {
        filterContactPair(c1, c2, b1, b2) { return ignored.has(pairKey(b1, b2)) ? null : RAPIER.SolverFlags.COMPUTE_IMPULSE; },
        filterIntersectionPair() { return true; },
    };
    // What touches what where the model starts: one step of no time with a wider reach for contacts. Pairs within
    // `gap` are glued (glue below), at the middle of where they touch; pairs more than `depth` into each other are
    // overlaps (above).
    const touching = new Map();   // pairKey -> {a, b (null: the ground), n, sum: [x, y, z]}
    let probed = false;
    function separateOverlaps(depth = 0.003, gap = 0.01) {
        const keep = world.timestep, g = world.gravity, ip = world.integrationParameters;
        const reach = ip.normalizedPredictionDistance;
        world.timestep = 1e-7;
        world.gravity = { x: 0, y: 0, z: 0 };
        ip.normalizedPredictionDistance = Math.max(reach, gap * 1.5);
        // contacts found, none pushed: an overlap pushed apart in no time leaves huge impulses the next steps start
        // from (warm starting), and the model blows up
        const list = [...bodies.values()];
        for (const b of list) for (const c of b.colliders) c.setActiveHooks(RAPIER.ActiveHooks.FILTER_CONTACT_PAIRS);
        world.step(events, { filterContactPair: () => RAPIER.SolverFlags.EMPTY, filterIntersectionPair: () => true });
        const byHandle = new Map(list.map((b) => [b.body.handle, b]));
        const q = new THREE.Quaternion(), v = new THREE.Vector3();
        for (const b of list)
            for (const c of b.colliders)
                world.contactPairsWith(c, (other) => {
                    const ob = other.parent();
                    if (!ob || ob.handle === b.body.handle) return;
                    const isGround = ground.body && ob.handle === ground.body.handle;
                    const nb = byHandle.get(ob.handle);
                    if (!isGround && (!nb || nb.body.handle < b.body.handle)) return;   // each pair once
                    let deep = false, near = false;
                    const sum = [0, 0, 0], lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
                    let n = 0;
                    world.contactPair(c, other, (m, flipped) => {
                        const c1 = flipped ? other : c;
                        const t = c1.translation(), r = c1.rotation();
                        q.set(r.x, r.y, r.z, r.w);
                        for (let i = 0; i < m.numContacts(); ++i) {
                            const d = m.contactDist(i);
                            if (d < -depth) deep = true;
                            if (d > gap) continue;
                            near = true;
                            const lp = m.localContactPoint1(i);
                            v.set(lp.x, lp.y, lp.z).applyQuaternion(q);
                            const w = [v.x + t.x, v.y + t.y, v.z + t.z];
                            for (let k = 0; k < 3; ++k) { sum[k] += w[k]; lo[k] = Math.min(lo[k], w[k]); hi[k] = Math.max(hi[k], w[k]); }
                            ++n;
                        }
                    });
                    const key = pairKey(b.body.handle, ob.handle);
                    if (deep && !isGround) ignored.add(key);
                    if (near && n) {
                        const e = touching.get(key) || { a: b, b: isGround ? null : nb, n: 0, sum: [0, 0, 0], lo: [Infinity, Infinity, Infinity], hi: [-Infinity, -Infinity, -Infinity] };
                        e.n += n;
                        for (let k = 0; k < 3; ++k) { e.sum[k] += sum[k]; e.lo[k] = Math.min(e.lo[k], lo[k]); e.hi[k] = Math.max(e.hi[k], hi[k]); }
                        touching.set(key, e);
                    }
                });
        if (!ignored.size)
            for (const b of list) for (const c of b.colliders) c.setActiveHooks(RAPIER.ActiveHooks.NONE);
        for (const b of list) {
            b.body.setTranslation({ x: b.centre[0], y: b.centre[1], z: b.centre[2] }, false);
            b.body.setRotation({ w: 1, x: 0, y: 0, z: 0 }, false);
            b.body.setLinvel({ x: 0, y: 0, z: 0 }, false);
            b.body.setAngvel({ x: 0, y: 0, z: 0 }, false);
        }
        world.timestep = keep;
        world.gravity = g;
        ip.normalizedPredictionDistance = reach;
        probed = true;
        return ignored.size;
    }

    // The ground: a big fixed slab with its top at y.
    function addGround(y, size) {
        const body = world.createRigidBody(RAPIER.RigidBodyDesc.fixed().setTranslation(0, y - 0.5, 0));
        world.createCollider(RAPIER.ColliderDesc.cuboid(size, 0.5, size).setFriction(0.8), body);
        ground.body = body; ground.y = y;
        return body;
    }

    // Glue: a fixed joint between objects that touch (their boxes meet within `gap` metres), and from each object to the
    // ground it stands on. `strength` 1: a joint breaks when its two halves are 6 mm apart or turned 1.5 degrees;
    // 2 takes twice that; 0: no glue at all.
    function glue(strength = 1, gap = 0.01) {
        if (!(strength > 0)) return 0;
        if (!probed) separateOverlaps(0.003, gap);
        let made = 0;
        // The glue is a joint whose six motors hold the two halves where they are, each with the most force (torque) the
        // glue can give: the weaker material's strength (Pa) times the patch they touch on (d0 x d1, the contacts'
        // span); torque: that strength times the patch's section modulus (d0 d1^2 / 6, about its weak way). Weight carried
        // by pressing is the contact's, not the glue's; what pulls, slides or bends past that makes the motors give, the
        // halves move apart, and the joint breaks (checkJoints).
        const motor = o.motorStiffness || 1e6;   // softer lets a tall thin thing (a brick wall) buckle under its own weight
        const joinAt = (a, b, p, d0, d1, side) => {
            // two objects side by side (where they touch stands upright: slab to slab, brick to brick in a course) are
            // glued weaker than the material (a joint, not the whole section): a slab left hanging off its columns comes
            // down. What stands on something (a slab on its columns, a course on the one below) and the ground keep it all.
            const sigma = (o.glueStrength || Math.min(a.glue, b ? b.glue : a.glue)) * strength * (side ? BETWEEN : 1), area = d0 * d1;
            const la = { x: p[0] - a.centre[0], y: p[1] - a.centre[1], z: p[2] - a.centre[2] };
            const lb = b ? { x: p[0] - b.centre[0], y: p[1] - b.centre[1], z: p[2] - b.centre[2] }
                         : { x: p[0], y: p[1] - (ground.y - 0.5), z: p[2] };
            const data = RAPIER.JointData.generic(la, lb, { x: 1, y: 0, z: 0 }, 0);
            const j = world.createImpulseJoint(data, a.body, b ? b.body : ground.body, true);
            const force = sigma * area, torque = (sigma * d0 * d1 * d1) / 6;
            // (Rapier's JavaScript gives a generic joint no motor calls of its own: its joint set's are used)
            for (const axis of [0, 1, 2, 3, 4, 5]) {
                j.rawSet.jointConfigureMotorPosition(j.handle, axis, 0, motor, (o.motorDamping || 2) * Math.sqrt(motor));
                j.rawSet.jointSetMotorMaxForce(j.handle, axis, axis < 3 ? force : torque);
            }
            joints.push({ joint: j, a, b, la: [la.x, la.y, la.z], lb: [lb.x, lb.y, lb.z], strength, force });
            ++made;
        };
        for (const e of touching.values()) {
            const p = [e.sum[0] / e.n, e.sum[1] / e.n, e.sum[2] / e.n];
            const raw = [0, 1, 2].map((k) => e.hi[k] - e.lo[k]);
            const side = raw[1] > Math.min(raw[0], raw[2]);   // thinnest across x or z: an upright face (y is up)
            const d = raw.map((x) => Math.max(x, 0.05)).sort((x, y) => y - x);
            if (!e.b) { if (e.a.dynamic) joinAt(e.a, null, p, d[0], d[1], false); continue; }
            if (!e.a.dynamic && !e.b.dynamic) continue;
            // the moving one first (a joint needs at least one that moves)
            if (e.a.dynamic) joinAt(e.a, e.b, p, d[0], d[1], side); else joinAt(e.b, e.a, p, d[0], d[1], side);
        }
        // Glued models hold only with much solver work: a tall stack of many glued pieces (a brick wall) is soft with
        // less and sways over. More than 600 pieces get less, or it gets slow (2000 glued bricks 3 m high: about 40 ms
        // a step in the window; they stand, a dry stack of them does not).
        if (made && !o.iterations) world.numSolverIterations = bodies.size <= 600 ? 48 : 24;
        return made;
    }

    // A joint's strain: how far apart its two anchors are now, and how far its halves turned against each other.
    const qa = new THREE.Quaternion(), qb = new THREE.Quaternion(), va = new THREE.Vector3(), vb = new THREE.Vector3();
    function strain(j) {
        const A = j.a.body, B = j.b ? j.b.body : ground.body;
        const ra = A.rotation(), rb = B.rotation(), ta = A.translation(), tb = B.translation();
        qa.set(ra.x, ra.y, ra.z, ra.w); qb.set(rb.x, rb.y, rb.z, rb.w);
        va.fromArray(j.la).applyQuaternion(qa).add(new THREE.Vector3(ta.x, ta.y, ta.z));
        vb.fromArray(j.lb).applyQuaternion(qb).add(new THREE.Vector3(tb.x, tb.y, tb.z));
        return { gap: va.distanceTo(vb), turn: qa.angleTo(qb) };
    }
    // A joint breaks on what happens after the model has taken its own weight: its strain then is its start.
    function checkJoints() {
        const keep = [];
        for (const j of joints) {
            const s = strain(j);
            if (!j.base) j.base = s;
            // (the glue's strength is in its motors' force; how far they may give before it breaks is the same for all)
            // a solver's jitter on a big model is a few millimetres and a degree or two for a step or two: a joint breaks
            // only when it has given 1 cm or 3 degrees for 4 steps running
            if (s.gap - j.base.gap > 0.01 || s.turn - j.base.turn > (3 * Math.PI) / 180) j.over = (j.over || 0) + 1;
            else j.over = 0;
            if (j.over >= 4) {
                world.removeImpulseJoint(j.joint, true);
                ++broken;
            } else keep.push(j);
        }
        joints = keep;
    }

    function oneStep() {
        if (quake) {
            const t = time - quake.start;
            if (t > quake.seconds) {
                quake.body.setNextKinematicTranslation({ x: 0, y: ground.y - 0.5, z: 0 });
                if (t > quake.seconds + DT) quake = null;
            } else {
                const ramp = Math.min(1, t / 1, (quake.seconds - t) / 1);
                const x = quake.amplitude * ramp * Math.sin(2 * Math.PI * quake.frequency * t);
                const z = 0.6 * quake.amplitude * ramp * Math.sin(2 * Math.PI * quake.frequency * 0.73 * t + 1);
                quake.body.setNextKinematicTranslation({ x, y: ground.y - 0.5, z });
            }
        }
        if (wind) {
            for (const b of bodies.values()) {
                if (!b.dynamic) continue;
                // the face it shows the wind (its box), the drag of a blunt body; a little gust
                const s = b.box.getSize(vb);
                const area = Math.abs(wind.dir[0]) * s.y * s.z + Math.abs(wind.dir[2]) * s.x * s.y;
                const gust = 1 + 0.25 * Math.sin(time * 1.7 + b.centre[0] * 0.3);
                const f = 0.5 * 1.225 * wind.speed * wind.speed * 1.2 * area * gust * DT;
                b.body.applyImpulse({ x: wind.dir[0] * f, y: 0, z: wind.dir[2] * f }, true);
            }
        }
        if (ignored.size) world.step(events, hooks); else world.step();
        time += DT;
        ++steps;
        // the first half second everything settles onto what it stands on: no joint breaks yet
        if (joints.length && time > 0.5) checkJoints();
    }

    // Time on by dt (fixed steps; at most a quarter of a second at once).
    function step(dt) {
        acc = Math.min(acc + dt, 0.25);
        const t0 = performance.now();
        let n = 0;
        while (acc >= DT - 1e-9) { oneStep(); acc -= DT; ++n; }
        if (n) stepMs = (performance.now() - t0) / n;
        return n;
    }

    // n steps at once (the AI's physicsRun), timed like step()
    function runSteps(n) {
        const t0 = performance.now();
        for (let i = 0; i < n; ++i) oneStep();
        if (n) stepMs = (performance.now() - t0) / n;
        return n;
    }

    // ---- tools
    function remove(id) {
        const b = bodies.get(id);
        if (!b) return false;
        joints = joints.filter((j) => {
            if (j.a === b || j.b === b) { world.removeImpulseJoint(j.joint, true); return false; }
            return true;
        });
        world.removeRigidBody(b.body);
        bodies.delete(id);
        // what rested on it wakes up (a sleeping body would stay in the air)
        for (const x of bodies.values()) if (x.dynamic) x.body.wakeUp();
        return true;
    }
    // An impulse out from `at` on every body within `radius` (speed metres per second at the centre, less further out).
    function blast(at, radius, speed) {
        let hit = 0;
        const near = new THREE.Vector3(), box = new THREE.Box3(), off = new THREE.Vector3(), p = new THREE.Vector3().fromArray(at);
        for (const b of bodies.values()) {
            if (!b.dynamic) continue;
            const t = b.body.translation();
            const d = new THREE.Vector3(t.x - at[0], t.y - at[1], t.z - at[2]);
            // how far from the body itself (its box where it is now), not its centre: a long wall is hit at its face
            box.copy(b.box).translate(off.set(t.x - b.centre[0], t.y - b.centre[1], t.z - b.centre[2]));
            const r = box.clampPoint(p, near).distanceTo(p);
            if (r > radius) continue;
            const k = speed * (1 - r / radius) * b.body.mass();
            d.normalize();
            if (!Number.isFinite(d.x)) d.set(0, 1, 0);
            b.body.applyImpulse({ x: d.x * k, y: d.y * k + 0.2 * k, z: d.z * k }, true);
            ++hit;
        }
        return hit;
    }
    // A push on one body at a point, `speed` metres per second along `dir`.
    function push(id, at, dir, speed) {
        const b = bodies.get(id);
        if (!b || !b.dynamic) return false;
        const k = speed * b.body.mass();
        b.body.applyImpulseAtPoint({ x: dir[0] * k, y: dir[1] * k, z: dir[2] * k }, { x: at[0], y: at[1], z: at[2] }, true);
        return true;
    }
    // A heavy steel ball from `from` towards `to` at `speed`.
    function ball(from, to, radius = 0.6, speed = 15, density = 7850) {
        const d = new THREE.Vector3(to[0] - from[0], to[1] - from[1], to[2] - from[2]).normalize();
        const body = world.createRigidBody(RAPIER.RigidBodyDesc.dynamic().setTranslation(from[0], from[1], from[2]).setCcdEnabled(true)
            .setLinvel(d.x * speed, d.y * speed, d.z * speed));
        world.createCollider(RAPIER.ColliderDesc.ball(radius).setDensity(density).setRestitution(0.1).setFriction(0.5), body);
        extras.push({ body, radius });
        return { body, radius, mass: (4 / 3) * Math.PI * radius ** 3 * density };  // body.mass() is 0 until the next step
    }
    // The ground shaken: amplitude metres, frequency per second, for seconds; what stands on it goes with it through
    // friction and its joints.
    function shake(amplitude = 0.15, frequency = 1.5, seconds = 8) {
        if (!ground.body) return false;
        if (ground.body.bodyType() !== RAPIER.RigidBodyType.KinematicPositionBased)
            ground.body.setBodyType(RAPIER.RigidBodyType.KinematicPositionBased, true);
        quake = { body: ground.body, amplitude, frequency, seconds, start: time };
        for (const b of bodies.values()) if (b.dynamic) b.body.wakeUp();
        return true;
    }
    function blow(dir, speed) {
        if (!(speed > 0)) { wind = null; return false; }
        const v = new THREE.Vector3(dir[0], 0, dir[2]).normalize();
        wind = { dir: [v.x, 0, v.z], speed };
        for (const b of bodies.values()) if (b.dynamic) b.body.wakeUp();
        return true;
    }

    // How far each body went from where it started: [{id, moved, matrix (16, column-major: start to now, world)}].
    const m4 = new THREE.Matrix4(), q4 = new THREE.Quaternion(), p4 = new THREE.Vector3(), one = new THREE.Vector3(1, 1, 1);
    function delta(b) {
        const t = b.body.translation(), r = b.body.rotation();
        q4.set(r.x, r.y, r.z, r.w);
        m4.compose(p4.set(t.x, t.y, t.z), q4, one);
        const back = new THREE.Matrix4().makeTranslation(-b.centre[0], -b.centre[1], -b.centre[2]);
        return m4.clone().multiply(back);
    }
    function moved() {
        const out = [];
        for (const b of bodies.values()) {
            if (!b.dynamic) continue;
            const t = b.body.translation();
            const d = Math.hypot(t.x - b.centre[0], t.y - b.centre[1], t.z - b.centre[2]);
            const r = b.body.rotation();
            const turn = 2 * Math.acos(Math.min(1, Math.abs(r.w)));
            const matrix = delta(b).toArray();
            for (const id of b.members || [b.id]) out.push({ id, moved: d, turn, matrix });
        }
        return out;
    }
    function stats() {
        let awake = 0, fallen = 0, mass = 0;
        const shapes = { hull: 0, parts: 0, box: 0, group: 0 };
        for (const b of bodies.values()) shapes[b.shape] = (shapes[b.shape] || 0) + 1;
        for (const b of bodies.values()) {
            if (!b.dynamic) continue;
            mass += b.body.mass();
            if (!b.body.isSleeping()) ++awake;
            const t = b.body.translation();
            if (Math.hypot(t.x - b.centre[0], t.y - b.centre[1], t.z - b.centre[2]) > 0.25) ++fallen;
        }
        return { bodies: bodies.size, objects: [...bodies.values()].reduce((t, b) => t + (b.members ? b.members.length : 1), 0), dynamic: [...bodies.values()].filter((b) => b.dynamic).length, joints: joints.length, broken, awake,
                 moved: fallen, mass: Math.round(mass), time: Math.round(time * 1000) / 1000, steps, stepMs: Math.round(stepMs * 100) / 100,
                 quake: !!quake, wind: wind ? wind.speed : 0, balls: extras.length, shapes, overlaps: ignored.size,
                 sheets: [...bodies.values()].filter((b) => b.sheet).length };
    }

    // Pairs of objects in touch now (a check: a model whose pieces overlap fights its own glue), and the joints' largest
    // strain (metres, degrees).
    function contacts() {
        let n = 0;
        for (const b of bodies.values())
            for (const c of b.colliders) world.contactPairsWith(c, (other) => { if (other.parent() && other.parent().handle > b.body.handle) ++n; });
        let gap = 0, turn = 0;
        for (const j of joints) { const st = strain(j); gap = Math.max(gap, st.gap); turn = Math.max(turn, st.turn); }
        return { pairs: n, maxGap: Math.round(gap * 1e4) / 1e4, maxTurn: Math.round(turn * 180 / Math.PI * 100) / 100 };
    }
    return { separateOverlaps, get overlaps() { return ignored.size; }, contacts, world, bodies, extras, add, addGroup, addGround, glue, step, oneStep, runSteps, remove, blast, push, ball, shake, blow, moved, delta, stats,
             get time() { return time; }, get joints() { return joints; }, free() { events.free(); world.free(); } };
}
