// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-TEX (docs/commands/render_window.md): texture coordinates in metres for models that have none (Sophicfire
// has no texture mapping of its own), so a texture's tile size is real-world without any UV work.
//
// Floors, roofs and anything facing up or down (|normal.y| >= 0.7, the page is Y up): u, v = x, z, the plan.
// Walls and other steep faces: unrolled along the surface. A triangle's u runs along the horizontal of its own plane
// and v up its slope; from a first triangle the coordinates are carried across shared edges to the neighbours, so a
// curved wall gets its length along the curve (no stretching), vertical walls start at their real height (courses line
// up from wall to wall) and a straight wall's u is its distance along the wall. Where the walk comes back round to
// itself (a closed cylinder) the vertex is doubled and the seam is there.
//
// Input: positions and normals (Float32Array, xyz each) and triangles (indices). Output: new positions, normals, uvs
// and indices (vertices doubled only where two triangles want different coordinates).

const FLOOR = 0.7;

export function surfaceUv(pos, nor, index) {
    const nTri = index.length / 3;
    const triUv = new Float32Array(nTri * 6);  // u, v of each corner
    const done = new Uint8Array(nTri);
    const fn = new Float32Array(nTri * 3);  // face normal (oriented like the vertex normals)
    const P = (v, k) => pos[3 * v + k];
    for (let t = 0; t < nTri; ++t) {
        const a = index[3 * t], b = index[3 * t + 1], c = index[3 * t + 2];
        const ux = P(b, 0) - P(a, 0), uy = P(b, 1) - P(a, 1), uz = P(b, 2) - P(a, 2);
        const vx = P(c, 0) - P(a, 0), vy = P(c, 1) - P(a, 1), vz = P(c, 2) - P(a, 2);
        let nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const l = Math.hypot(nx, ny, nz) || 1;
        nx /= l; ny /= l; nz /= l;
        if (nor) {
            const sx = nor[3 * a] + nor[3 * b] + nor[3 * c], sy = nor[3 * a + 1] + nor[3 * b + 1] + nor[3 * c + 1], sz = nor[3 * a + 2] + nor[3 * b + 2] + nor[3 * c + 2];
            if (nx * sx + ny * sy + nz * sz < 0) { nx = -nx; ny = -ny; nz = -nz; }
        }
        fn[3 * t] = nx; fn[3 * t + 1] = ny; fn[3 * t + 2] = nz;
    }
    // A wall triangle's own axes: t along the horizontal of its plane, b up its slope.
    const axes = (t) => {
        const nx = fn[3 * t], ny = fn[3 * t + 1], nz = fn[3 * t + 2];
        let tx = nz, tz = -nx;
        const l = Math.hypot(tx, tz) || 1;
        tx /= l; tz /= l;
        // b = n x t (t has no y)
        const bx = -ny * tz, by = nz * tx - nx * tz, bz = ny * tx;
        return [tx, 0, tz, bx, by, bz];
    };
    // Edges shared by two triangles.
    const nV = pos.length / 3;
    const edges = new Map();
    const ekey = (i, j) => (i < j ? i * nV + j : j * nV + i);
    for (let t = 0; t < nTri; ++t)
        for (let k = 0; k < 3; ++k) {
            const key = ekey(index[3 * t + k], index[3 * t + (k + 1) % 3]);
            const e = edges.get(key);
            if (e === undefined) edges.set(key, t);
            else if (!Array.isArray(e)) edges.set(key, [e, t]);  // a third triangle on an edge (not a surface) is left out
        }
    const neighbours = (t) => {
        const out = [];
        for (let k = 0; k < 3; ++k) {
            const e = edges.get(ekey(index[3 * t + k], index[3 * t + (k + 1) % 3]));
            if (Array.isArray(e)) out.push(e[0] === t ? e[1] : e[0]);
        }
        return out;
    };
    const isWall = (t) => Math.abs(fn[3 * t + 1]) < FLOOR;
    const queue = new Int32Array(nTri);
    for (let s = 0; s < nTri; ++s) {
        if (done[s]) continue;
        if (!isWall(s)) {
            for (let k = 0; k < 3; ++k) { const v = index[3 * s + k]; triUv[6 * s + 2 * k] = P(v, 0); triUv[6 * s + 2 * k + 1] = -P(v, 2); }
            done[s] = 1;
            continue;
        }
        // A new walk over the walls joined to this one.
        const [tx, ty, tz, bx, by, bz] = axes(s);
        for (let k = 0; k < 3; ++k) {
            const v = index[3 * s + k];
            triUv[6 * s + 2 * k] = P(v, 0) * tx + P(v, 1) * ty + P(v, 2) * tz;
            triUv[6 * s + 2 * k + 1] = P(v, 0) * bx + P(v, 1) * by + P(v, 2) * bz;
        }
        done[s] = 1;
        let head = 0, tail = 0;
        queue[tail++] = s;
        while (head < tail) {
            const t = queue[head++];
            for (const n of neighbours(t)) {
                if (done[n] || !isWall(n)) continue;
                // The corners n shares with t keep t's coordinates; the third is placed in n's own plane from them.
                const known = [];
                let third = -1;
                for (let k = 0; k < 3; ++k) {
                    const v = index[3 * n + k];
                    let at = -1;
                    for (let j = 0; j < 3; ++j) if (index[3 * t + j] === v) at = j;
                    if (at >= 0) { triUv[6 * n + 2 * k] = triUv[6 * t + 2 * at]; triUv[6 * n + 2 * k + 1] = triUv[6 * t + 2 * at + 1]; known.push(k); }
                    else third = k;
                }
                if (third < 0 || known.length < 2) continue;
                const [ntx, nty, ntz, nbx, nby, nbz] = axes(n);
                const v3 = index[3 * n + third];
                let u = 0, w = 0;
                for (const k of known) {
                    const v = index[3 * n + k];
                    const dx = P(v3, 0) - P(v, 0), dy = P(v3, 1) - P(v, 1), dz = P(v3, 2) - P(v, 2);
                    u += triUv[6 * n + 2 * k] + dx * ntx + dy * nty + dz * ntz;
                    w += triUv[6 * n + 2 * k + 1] + dx * nbx + dy * nby + dz * nbz;
                }
                triUv[6 * n + 2 * third] = u / known.length;
                triUv[6 * n + 2 * third + 1] = w / known.length;
                done[n] = 1;
                queue[tail++] = n;
            }
        }
    }
    // Vertices with their coordinates; one doubled where two triangles want different ones.
    const outPos = [], outNor = [], outUv = [];
    const outIdx = new Uint32Array(index.length);
    const given = new Map();  // vertex -> [[newIndex, u, v], ...]
    for (let t = 0; t < nTri; ++t)
        for (let k = 0; k < 3; ++k) {
            const v = index[3 * t + k], u = triUv[6 * t + 2 * k], w = triUv[6 * t + 2 * k + 1];
            let list = given.get(v);
            if (!list) given.set(v, (list = []));
            let at = -1;
            for (const g of list) if (Math.abs(g[1] - u) < 1e-4 && Math.abs(g[2] - w) < 1e-4) { at = g[0]; break; }
            if (at < 0) {
                at = outPos.length / 3;
                outPos.push(pos[3 * v], pos[3 * v + 1], pos[3 * v + 2]);
                if (nor) outNor.push(nor[3 * v], nor[3 * v + 1], nor[3 * v + 2]);
                outUv.push(u, w);
                list.push([at, u, w]);
            }
            outIdx[3 * t + k] = at;
        }
    return { position: new Float32Array(outPos), normal: nor ? new Float32Array(outNor) : null, uv: new Float32Array(outUv), index: outIdx };
}
