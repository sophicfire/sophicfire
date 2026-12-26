// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// The model drawn in a few large pieces rather than object by object: the meshes whose materials are the same in every
// value are put together and drawn at once. A model of 800 objects otherwise costs about 1000 draws a frame and a GPU
// pipeline for each object. The meshes themselves stay as they are (picking, walking, layers and materials use them)
// and are not in the scene; update(meshes) says which of them show now, and only the pieces that changed are made
// again. A piece holds up to LIMIT triangles, its meshes near each other, so that what is out of view is still skipped.
import { BufferGeometry, BufferAttribute, Group, Mesh, Sphere, Box3 } from '/app/tidewater/src/engine/index.js';

const LIMIT = 100000;   // triangles in a piece (a larger object is a piece by itself)
const CELL = 40;        // metres: the meshes of a first load are taken cell by cell

// everything about a material that shows: two materials with the same key draw the same
const value = (v) => (v && typeof v === 'object' ? (v.toArray ? v.toArray() : Array.from(v)) : v);
function keyOf(mesh) {
    const m = mesh.material;
    const state = m.pipelineKey().split('.').slice(2).join('.');   // without its id and version
    const values = m.uniformBlock.order.map((k) => [k, value(m.uniforms[k].value)]);
    return JSON.stringify([state, m.defines, m.vertex, m.surface, m.shadow, m.output, m.lit, !!m.isGlass, values,
        mesh.castShadow, mesh.receiveShadow, mesh.layers.mask,
        // its textures by which they are (the library's are shared: two parts of one material go into one piece), and
        // whether the mesh has coordinates for them
        Object.entries(m.bindings).map(([k, b]) => [k, b && b.texture && b.texture.isTexture ? 't' + b.texture.id : 'm' + m.id]), !!mesh.geometry.attributes.uv]);
}

export class Batches {
    constructor(parent) {
        this.parent = parent;
        this.entries = new Map();     // mesh -> { key, material, geometry, piece }
        this.pieces = new Map();      // key -> [piece]
        this.materials = new Map();   // key -> the material its pieces share
        this.lift = new Group();      // the pieces of the meshes lifted out (one group being dragged): they move together
        parent.add(this.lift);
    }

    get count() { let n = 0; for (const l of this.pieces.values()) n += l.length; return n; }

    // lifted: the meshes drawn under `lift` instead, in pieces of their own that share the others' materials (so
    // nothing new is compiled)
    update(meshes, lifted = null) {
        const want = new Set(meshes), dirty = new Set(), fresh = [];
        for (const [mesh, e] of this.entries) {
            if (want.has(mesh) && mesh.material === e.material && mesh.geometry === e.geometry && e.up === !!(lifted && lifted.has(mesh))) continue;
            e.piece.meshes.splice(e.piece.meshes.indexOf(mesh), 1);
            e.piece.triangles -= mesh.geometry.index.count / 3;
            dirty.add(e.piece);
            this.entries.delete(mesh);
        }
        for (const mesh of want) if (!this.entries.has(mesh)) {
            if (!mesh.geometry.boundingBox) mesh.geometry.computeBoundingBox();
            const b = mesh.geometry.boundingBox;
            fresh.push({ mesh, i: Math.floor((b.min.x + b.max.x) / 2 / CELL), j: Math.floor((b.min.z + b.max.z) / 2 / CELL) });
        }
        fresh.sort((a, b) => a.i - b.i || a.j - b.j);   // (a stable sort: the order in a cell holds)
        for (const { mesh } of fresh) {
            const up = !!(lifted && lifted.has(mesh)), base = keyOf(mesh), key = up ? 'up ' + base : base, n = mesh.geometry.index.count / 3;
            let list = this.pieces.get(key);
            if (!list) this.pieces.set(key, list = []);
            let piece = list.find((p) => !p.triangles || p.triangles + n <= LIMIT);
            if (!piece) list.push(piece = { key, base, up, meshes: [], triangles: 0, drawn: null });
            piece.meshes.push(mesh);
            piece.triangles += n;
            dirty.add(piece);
            this.entries.set(mesh, { key, material: mesh.material, geometry: mesh.geometry, piece, up });
        }
        for (const piece of dirty) this._make(piece);
        // a material goes with its last piece, after the new pieces are in: an object changed keeps its pipeline
        for (const [key, list] of this.pieces) if (!list.length) {
            this.pieces.delete(key);
            const base = key.startsWith('up ') ? key.slice(3) : key;
            if (this.pieces.has(base) || this.pieces.has('up ' + base)) continue;   // its other pieces use it
            const m = this.materials.get(base);
            if (m) m.dispose();
            this.materials.delete(base);
        }
        return dirty.size;
    }

    // every mesh by itself with its own material, for measuring; returns what puts the pieces back
    oneByOne() {
        const pieces = [...this.pieces.values()].flat().map((p) => p.drawn), meshes = [...this.entries.keys()];
        for (const p of pieces) this.parent.remove(p);
        for (const m of meshes) this.parent.add(m);
        return () => { for (const m of meshes) this.parent.remove(m); for (const p of pieces) this.parent.add(p); };
    }

    _make(piece) {
        if (piece.drawn) {
            (piece.up ? this.lift : this.parent).remove(piece.drawn);
            piece.drawn.geometry.dispose();
            piece.drawn = null;
        }
        if (!piece.meshes.length) {
            const list = this.pieces.get(piece.key);
            list.splice(list.indexOf(piece), 1);
            return;
        }
        let nv = 0, ni = 0;
        for (const m of piece.meshes) { nv += m.geometry.attributes.position.count; ni += m.geometry.index.count; }
        const P = new Float32Array(nv * 3), N = new Float32Array(nv * 3), I = new Uint32Array(ni);
        const U = piece.meshes.every((m) => m.geometry.attributes.uv) ? new Float32Array(nv * 2) : null;   // a textured material's coordinates
        const box = new Box3();
        let v = 0, i = 0;
        for (const m of piece.meshes) {
            const g = m.geometry, idx = g.index.array;
            P.set(g.attributes.position.array, v * 3);
            N.set(g.attributes.normal.array, v * 3);
            if (U) U.set(g.attributes.uv.array, v * 2);
            for (let k = 0; k < idx.length; k++) I[i + k] = idx[k] + v;
            v += g.attributes.position.count;
            i += idx.length;
            box.union(g.boundingBox);
        }
        const geo = new BufferGeometry();
        geo.setAttribute('position', new BufferAttribute(P, 3));
        geo.setAttribute('normal', new BufferAttribute(N, 3));
        if (U) geo.setAttribute('uv', new BufferAttribute(U, 2));
        geo.setIndex(new BufferAttribute(I, 1));
        geo.boundingBox = box;
        geo.boundingSphere = box.getBoundingSphere(new Sphere());
        const first = piece.meshes[0];
        let mat = this.materials.get(piece.base);
        if (!mat) {
            // a copy of its own: the first mesh's goes with its object
            mat = first.material.clone();
            mat.__forgetsPipelines = false;
            this.materials.set(piece.base, mat);
        }
        const d = new Mesh(geo, mat);
        d.name = 'model-piece';
        d.castShadow = first.castShadow;
        d.receiveShadow = first.receiveShadow;
        d.layers.mask = first.layers.mask;
        (piece.up ? this.lift : this.parent).add(d);
        d.updateMatrixWorld(true);
        piece.drawn = d;
    }
}
