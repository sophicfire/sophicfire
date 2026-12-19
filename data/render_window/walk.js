// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-PLAY (docs/commands/render_window.md): a first-person walker with collisions, for the render window's
// interactive mode. The model's triangles go into a grid of cells once (per model change); the walker is a Capsule
// (0.3 m round, from a step above the feet to the head; eyes 1.6 m above the feet) moved in small fixed steps:
// gravity, walking and running, a jump, sliding along walls; the feet on the floor found by rays down, so steps up to
// STEP high (a stair, a kerb) are walked up and down and ramps followed. Learnt from the pattern of three.js's public "games_fps" example (Octree + Capsule; its triangle-capsule test is
// used), written here.
//
// No imports: createWalker(THREE, Octree, Capsule, options) is given them, so the same file runs in the page and in
// the tests (tests/code/test_walk.cpp runs it in Sophicfire's own JavaScript engine). Metres, Y up.

export function createWalker(THREE, Octree, Capsule, options) {
    const o = options || {};
    const R = o.radius || 0.3;          // the body's radius
    const EYE = o.eye || 1.6;           // eyes above the feet
    const HEAD = EYE + 0.15;            // the top of the head
    const STEP = o.step || 0.25;        // the highest step walked up without a jump
    const WALK = o.walk || 1.6, RUN = o.run || 4.5;   // m/s
    const JUMP = o.jump || 4.2;         // m/s up: about 0.9 m high
    const GRAVITY = o.gravity || 9.81;
    const SUB = 1 / 120;
    const ground = typeof o.ground === 'number' ? o.ground : null;
    // or a ground that rises and falls (an environment's terrain): its height at (x, z); a floor above it wins
    const groundAt = typeof o.groundAt === 'function' ? o.groundAt : null;   // a ground plane under everything (none: null)                // one physics step (s)

    let ready = false, triangles = 0;    // ready: the grid below begun
    // The body: a capsule from a step above the feet to the top of the head, so a step or a kerb lower than STEP is not
    // a wall to it; the feet stand on the floor found by rays straight down (from the middle and four points round it).
    const capsule = new Capsule(new THREE.Vector3(0, STEP + R, 0), new THREE.Vector3(0, HEAD - R, 0), R);
    const velocity = new THREE.Vector3();
    const feetAt = new THREE.Vector3();          // the feet (the capsule follows them)
    let onFloor = false, yaw = 0, pitch = 0, eyeY = null;
    const start = { feet: new THREE.Vector3(), yaw: 0 };
    const tmpA = new THREE.Vector3(), tmpB = new THREE.Vector3();
    const ray = new THREE.Ray(new THREE.Vector3(), new THREE.Vector3(0, -1, 0));
    const hitPoint = new THREE.Vector3();

    // The triangles collided with, in a grid of CELL-metre cells (a big model's hundreds of thousands of triangles are
    // put in it in a second or two, where an Octree takes minutes): added from flat positions and indices (a transform
    // optional), then built. A triangle over many cells (a big ground) is in a list tested every time.
    const CELL = o.cell || 2;
    let verts = new Float32Array(9 * 4096), count = 0, cells = new Map(), big = [], stamp = new Int32Array(0), mark = 0;
    const tester = new Octree();                    // three.js's triangle / capsule test (it keeps nothing)
    const key = (ix, iy, iz) => ((ix + 32768) * 65536 + (iy + 32768)) * 65536 + (iz + 32768);
    function begin() { verts = new Float32Array(9 * 4096); count = 0; cells = new Map(); big = []; triangles = 0; ready = true; }
    function push(ax, ay, az, bx, by, bz, cx, cy, cz) {
        if (9 * (count + 1) > verts.length) { const v = new Float32Array(verts.length * 2); v.set(verts); verts = v; }
        const k = 9 * count;
        verts[k] = ax; verts[k + 1] = ay; verts[k + 2] = az; verts[k + 3] = bx; verts[k + 4] = by; verts[k + 5] = bz;
        verts[k + 6] = cx; verts[k + 7] = cy; verts[k + 8] = cz;
        const x0 = Math.floor(Math.min(ax, bx, cx) / CELL), x1 = Math.floor(Math.max(ax, bx, cx) / CELL);
        const y0 = Math.floor(Math.min(ay, by, cy) / CELL), y1 = Math.floor(Math.max(ay, by, cy) / CELL);
        const z0 = Math.floor(Math.min(az, bz, cz) / CELL), z1 = Math.floor(Math.max(az, bz, cz) / CELL);
        if ((x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1) > 512) big.push(count);
        else
            for (let x = x0; x <= x1; ++x) for (let y = y0; y <= y1; ++y) for (let z = z0; z <= z1; ++z) {
                const kk = key(x, y, z);
                const c = cells.get(kk);
                if (c) c.push(count); else cells.set(kk, [count]);
            }
        ++count;
    }
    function addMesh(position, index, matrix, minSize) {
        if (!ready) begin();
        // Tiny things (smaller than minSize across) are walked through: a screw or a leaf does not stop anyone.
        if (minSize > 0 && position.length >= 3) {
            let x0 = Infinity, y0 = Infinity, z0 = Infinity, x1 = -Infinity, y1 = -Infinity, z1 = -Infinity;
            for (let k = 0; k < position.length; k += 3) {
                x0 = Math.min(x0, position[k]); x1 = Math.max(x1, position[k]);
                y0 = Math.min(y0, position[k + 1]); y1 = Math.max(y1, position[k + 1]);
                z0 = Math.min(z0, position[k + 2]); z1 = Math.max(z1, position[k + 2]);
            }
            if (Math.hypot(x1 - x0, y1 - y0, z1 - z0) < minSize) return 0;
        }
        const n = index ? index.length : position.length / 3;
        const e = matrix && !matrix.equals(new THREE.Matrix4()) ? matrix.elements : null;
        const P = new Float32Array(9);
        let added = 0;
        for (let i = 0; i + 2 < n; i += 3) {
            for (let c = 0; c < 3; ++c) {
                const k = 3 * (index ? index[i + c] : i + c);
                let x = position[k], y = position[k + 1], z = position[k + 2];
                if (e) {
                    const w = 1 / (e[3] * x + e[7] * y + e[11] * z + e[15]);
                    const X = (e[0] * x + e[4] * y + e[8] * z + e[12]) * w, Y = (e[1] * x + e[5] * y + e[9] * z + e[13]) * w;
                    z = (e[2] * x + e[6] * y + e[10] * z + e[14]) * w; x = X; y = Y;
                }
                P[3 * c] = x; P[3 * c + 1] = y; P[3 * c + 2] = z;
            }
            // degenerate (no area): left out
            const ux = P[3] - P[0], uy = P[4] - P[1], uz = P[5] - P[2], vx = P[6] - P[0], vy = P[7] - P[1], vz = P[8] - P[2];
            const cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
            if (cx * cx + cy * cy + cz * cz < 1e-20) continue;
            push(P[0], P[1], P[2], P[3], P[4], P[5], P[6], P[7], P[8]);
            ++added;
        }
        triangles += added;
        return added;
    }
    function build() { if (!ready) begin(); stamp = new Int32Array(count); mark = 0; return triangles; }
    const tri = new THREE.Triangle();
    function triangleOf(i, t) {
        const k = 9 * i;
        t.a.set(verts[k], verts[k + 1], verts[k + 2]); t.b.set(verts[k + 3], verts[k + 4], verts[k + 5]); t.c.set(verts[k + 6], verts[k + 7], verts[k + 8]);
        return t;
    }
    // Every triangle in the cells a box (x0..x1 ...) touches, once each, given to fn(i).
    function eachIn(x0, y0, z0, x1, y1, z1, fn) {
        if (++mark > 2e9) { stamp.fill(0); mark = 1; }
        for (const i of big) fn(i);
        const a = Math.floor(x0 / CELL), b = Math.floor(x1 / CELL), c = Math.floor(y0 / CELL), d = Math.floor(y1 / CELL);
        const e = Math.floor(z0 / CELL), f = Math.floor(z1 / CELL);
        for (let x = a; x <= b; ++x) for (let y = c; y <= d; ++y) for (let z = e; z <= f; ++z) {
            const list = cells.get(key(x, y, z));
            if (!list) continue;
            for (const i of list) if (stamp[i] !== mark) { stamp[i] = mark; fn(i); }
        }
    }
    // As three.js's Octree.capsuleIntersect: pushed out of each triangle in turn; the total push, or false.
    const cap = new Capsule(), c0 = new THREE.Vector3(), c1 = new THREE.Vector3();
    function capsuleIntersect(capsule) {
        cap.copy(capsule);
        let hit = false;
        const r = capsule.radius;
        eachIn(Math.min(cap.start.x, cap.end.x) - r, Math.min(cap.start.y, cap.end.y) - r, Math.min(cap.start.z, cap.end.z) - r,
               Math.max(cap.start.x, cap.end.x) + r, Math.max(cap.start.y, cap.end.y) + r, Math.max(cap.start.z, cap.end.z) + r, (i) => {
            const res = tester.triangleCapsuleIntersect(cap, triangleOf(i, tri));
            if (res) { hit = true; cap.translate(res.normal.multiplyScalar(res.depth)); }
        });
        if (!hit) return false;
        const v = cap.getCenter(c0).sub(capsule.getCenter(c1));
        const depth = v.length();
        return depth > 0 ? { normal: v.normalize(), depth } : false;
    }

    function feet() { return feetAt.clone(); }
    function syncCapsule() {
        capsule.translate(tmpA.set(feetAt.x, feetAt.y + STEP + R, feetAt.z).sub(capsule.start));
    }
    function setFeet(p) { feetAt.copy(p); syncCapsule(); }
    // The highest floor under the body no higher than `top` (rays down from the middle and four points round it; both
    // sides of a triangle count: a floor drawn facing down, the inside of a closed solid; only floors one can stand on,
    // not steeper than 60 degrees), looked for down to `depth` metres (default 200).
    function floorUnder(x, z, top, depth) {
        if (!groundAt && (!ready || !triangles)) return null;
        let best = null;
        const d = R * 0.6, bottom = top - (depth || 200);
        // cell by cell down the column: the first cell with a floor gives it
        for (let y = Math.floor(top / CELL); y >= Math.floor(bottom / CELL) && best === null; --y) {
            const lo = Math.max(bottom, y * CELL), hi = Math.min(top, (y + 1) * CELL);
            eachIn(x - d, lo, z - d, x + d, hi, z + d, (i) => {
                triangleOf(i, tri);
                if (Math.abs(tri.getNormal(tmpB).y) < 0.5) return;
                for (const [dx, dz] of SPOTS) {
                    ray.origin.set(x + dx * d, top, z + dz * d);
                    if (!ray.intersectTriangle(tri.a, tri.b, tri.c, false, hitPoint)) continue;
                    if (hitPoint.y > top + 1e-6 || hitPoint.y < bottom) continue;
                    if (best === null || hitPoint.y > best) best = hitPoint.y;
                }
            });
        }
        // the ground everywhere (options.ground: the height of the scene's ground plane), when nothing is above it
        if (best === null && ground !== null && ground <= top + 1e-6 && ground >= bottom) best = ground;
        if (groundAt) {
            const g = groundAt(x, z);
            if (g <= top + 1e-6 && g >= bottom && (best === null || g > best)) best = g;
        }
        return best;
    }
    const SPOTS = [[0, 0], [1, 0], [-1, 0], [0, 1], [0, -1]];
    // The floor below a point (the nearest surface under it), or null.
    function floorBelow(p) { return floorUnder(p.x, p.z, p.y + 0.05); }
    // Stand at a point (an eye or a feet point: dropped onto the floor below it; none: kept, falling), looking `yawRad`.
    function placeAt(point, yawRad, isEye) {
        const p = new THREE.Vector3(point.x, point.y - (isEye ? EYE : 0), point.z);
        const f = floorUnder(p.x, p.z, p.y + (isEye ? EYE - 0.2 : 0.5));
        if (f !== null) p.y = f;
        setFeet(p);
        velocity.set(0, 0, 0);
        onFloor = f !== null;
        yaw = yawRad || 0; pitch = 0; eyeY = null;
        start.feet.copy(p); start.yaw = yaw;
        settle();
    }
    // Out of anything it starts inside.
    function settle() {
        if (!ready || !triangles) return;
        for (let i = 0; i < 8; ++i) {
            const r = capsuleIntersect(capsule);
            if (!r) break;
            feetAt.addScaledVector(r.normal, r.depth + 1e-4);
            syncCapsule();
        }
    }

    function forwardOf(target) { return target.set(-Math.sin(yaw), 0, -Math.cos(yaw)); }
    function rightOf(target) { return target.set(Math.cos(yaw), 0, -Math.sin(yaw)); }

    // One fixed step: what is pressed ({forward, back, left, right, run, jump}) moves it.
    function sub(input, dt) {
        const want = new THREE.Vector3();
        if (input.forward) want.add(forwardOf(tmpB));
        if (input.back) want.sub(forwardOf(tmpB));
        if (input.right) want.add(rightOf(tmpB));
        if (input.left) want.sub(rightOf(tmpB));
        if (want.lengthSq() > 0) want.normalize().multiplyScalar(input.run ? RUN : WALK);
        // On the ground the feet set the speed at once (almost); in the air a little steering.
        const k = onFloor ? Math.min(1, dt * 14) : Math.min(1, dt * 1.5);
        velocity.x += (want.x - velocity.x) * k;
        velocity.z += (want.z - velocity.z) * k;
        if (onFloor && input.jump) { velocity.y = JUMP; onFloor = false; }
        // Across: the body slides along what it meets.
        feetAt.x += velocity.x * dt;
        feetAt.z += velocity.z * dt;
        if (!onFloor) { velocity.y -= GRAVITY * dt; feetAt.y += velocity.y * dt; }
        syncCapsule();
        if (ready && triangles) {
            for (let i = 0; i < 3; ++i) {
                const r = capsuleIntersect(capsule);
                if (!r) break;
                if (r.normal.y < -0.5 && velocity.y > 0) velocity.y = 0;   // a ceiling
                // pushed out across only (up and down are the feet's), unless it is a ceiling or a floor met in the air
                const across = Math.abs(r.normal.y) < 0.7 || onFloor;
                if (across) {
                    tmpA.set(r.normal.x, 0, r.normal.z);
                    const l = tmpA.length();
                    if (l < 1e-6) break;
                    tmpA.multiplyScalar(r.depth / l);
                } else tmpA.copy(r.normal).multiplyScalar(r.depth);
                feetAt.add(tmpA);
                const n = tmpA.normalize();
                const vn = velocity.x * n.x + velocity.z * n.z;
                if (vn < 0) { velocity.x -= vn * n.x; velocity.z -= vn * n.z; }
                syncCapsule();
            }
        }
        // Down: the floor under the feet. Standing: up a step (no higher than STEP) or down one at once; falling: landing.
        const floor = floorUnder(feetAt.x, feetAt.z, feetAt.y + STEP + 0.02);
        if (onFloor) {
            if (floor !== null && feetAt.y - floor <= STEP + 0.05) feetAt.y = floor;
            else onFloor = false;
        } else if (velocity.y <= 0 && floor !== null && feetAt.y <= floor + 0.01) {
            feetAt.y = floor; velocity.y = 0; onFloor = true;
        }
        if (onFloor) velocity.y = 0;
        syncCapsule();
    }

    let left = 0;
    // Moves it by dt seconds (in fixed steps of 1/120 s; at most 0.25 s at once), falling back to the start when it
    // falls far below everything.
    function step(dt, input, lowest) {
        left = Math.min(left + Math.max(0, dt), 0.25);
        let n = 0;
        while (left >= SUB) { sub(input || {}, SUB); left -= SUB; ++n; }
        if (lowest !== undefined && feetAt.y < lowest - 50) respawn();
        return n;
    }
    function respawn() { setFeet(start.feet); velocity.set(0, 0, 0); yaw = start.yaw; pitch = 0; eyeY = null; settle(); }
    function look(dx, dy) {
        yaw -= dx;
        pitch = Math.max(-1.45, Math.min(1.45, pitch - dy));
    }
    // The camera at the eyes (rising up a step smoothly, as one does), turned by yaw and pitch. `dt`: the time since
    // the last call (0: at once).
    function applyTo(camera, dt) {
        const y = feetAt.y + EYE;
        eyeY = eyeY === null || !dt || Math.abs(y - eyeY) > 1 ? y : eyeY + (y - eyeY) * Math.min(1, dt * 12);
        camera.position.set(feetAt.x, eyeY, feetAt.z);
        camera.rotation.order = 'YXZ';
        camera.rotation.set(pitch, yaw, 0);
    }
    function eye() { return new THREE.Vector3(feetAt.x, feetAt.y + EYE, feetAt.z); }

    return {
        begin, addMesh, build, placeAt, step, look, applyTo, respawn, floorBelow, feet, eye,
        get triangles() { return triangles; },
        get onFloor() { return onFloor; },
        get yaw() { return yaw; }, set yaw(v) { yaw = v; },
        get pitch() { return pitch; }, set pitch(v) { pitch = v; },
        get velocity() { return velocity; },
        eyeHeight: EYE, radius: R, stepHeight: STEP,
    };
}
