// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card WEBGPU: an example scene for the render window, drawn with WebGPU. Wind: 120 000 particles blow past the model,
// each moved every frame by a compute shader on the graphics card (TSL, three.js's shading language written in
// JavaScript), turned aside by the model's box and coloured by their speed. Give it with render_window op=set_scene code=.
//
// A scene draws with WebGPU when it says so (export const renderer = 'webgpu') and imports 'three/webgpu' and
// 'three/tsl'. Where the system has no WebGPU, three.js draws it through WebGL 2 (sf.backend says which).
import * as THREE from 'three/webgpu';
import { Fn, If, abs, color, dot, float, hash, instanceIndex, instancedArray, length, max, min, mix, normalize, smoothstep, uniform, uv, vec3 } from 'three/tsl';

export const name = 'Wind (WebGPU)';
export const renderer = 'webgpu';

const COUNT = 120000;      // particles
const SPEED = 0.35;        // the wind, in model radii a second

export default function setup(sf) {
    const { scene } = sf;
    scene.background = new THREE.Color(0x0d1015);
    scene.add(new THREE.HemisphereLight(0xbcd4ff, 0x20242a, 1.2));
    const sun = new THREE.DirectionalLight(0xffffff, 1.6);
    sun.castShadow = true;
    scene.add(sun);
    sf.fitShadow(sun, { direction: new THREE.Vector3(-0.4, 1.0, 0.5) });

    const ground = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), new THREE.MeshStandardMaterial({ color: 0x1b1f26, roughness: 0.95 }));
    ground.rotation.x = -Math.PI / 2;
    ground.receiveShadow = true;
    scene.add(sf.stage(ground));

    // Where the wind blows: a thin sheet at a third of the model's height, as smoke in a wind tunnel, three radii upwind
    // and downwind (along x); uGround is the floor.
    const uCenter = uniform(new THREE.Vector3()), uHalf = uniform(new THREE.Vector3(1, 1, 1));
    const uLow = uniform(new THREE.Vector3()), uSize = uniform(new THREE.Vector3(1, 1, 1));
    const uRadius = uniform(1), uSpeed = uniform(1), uDt = uniform(0), uFrame = uniform(0), uGround = uniform(0);
    const place = () => {
        const b = sf.bounds, c = sf.center, r = Math.max(sf.radius, 1e-3);
        uCenter.value.copy(c);
        b.getSize(uHalf.value).multiplyScalar(0.5);
        uRadius.value = r;
        uSpeed.value = SPEED * r;
        const h = Math.max(b.max.y - b.min.y, r * 0.2);
        uGround.value = b.min.y;
        uLow.value.set(c.x - 3 * r, b.min.y + h * 0.3, c.z - 2 * r);
        uSize.value.set(6 * r, h * 0.06, 4 * r);
        ground.position.set(c.x, b.min.y - r * 0.001, c.z);
        ground.scale.setScalar(r * 14);
    };
    place();

    const pos = instancedArray(COUNT, 'vec3'), vel = instancedArray(COUNT, 'vec3');
    // A random point in the wind's box; seed tells the three numbers apart.
    const anywhere = (seed) => uLow.add(vec3(hash(seed), hash(seed.add(7)), hash(seed.add(13))).mul(uSize));

    const start = Fn(() => {
        pos.element(instanceIndex).assign(anywhere(instanceIndex));
        vel.element(instanceIndex).assign(vec3(uSpeed, 0, 0));
    })().compute(COUNT);

    const step = Fn(() => {
        const p = pos.element(instanceIndex), v = vel.element(instanceIndex);
        // The model's box: how far outside it (negative inside), and the way out.
        const q = abs(p.sub(uCenter)).sub(uHalf);
        const d = length(max(q, 0.0)).add(min(max(q.x, max(q.y, q.z)), 0.0));
        const out = normalize(p.sub(uCenter).div(uHalf.add(uRadius.mul(0.05))));
        const near = float(1).sub(d.div(uRadius.mul(0.6))).clamp(0, 1);
        // Near the model the wind loses the part that runs into it, so it slides along the faces, and is eased outward.
        const wind = vec3(uSpeed, 0, 0);
        const into = min(dot(wind, out), 0.0);
        const want = wind.sub(out.mul(into).mul(near.mul(1.6))).add(out.mul(uSpeed.mul(0.25)).mul(near));
        v.assign(mix(v, want, 0.12));
        p.addAssign(v.mul(uDt));
        p.y.assign(max(p.y, uGround));
        // Past the far side, or inside the model: blown in again on the near side.
        If(p.x.greaterThan(uLow.x.add(uSize.x)).or(d.lessThan(0)), () => {
            const seed = instanceIndex.add(uFrame.toUint().mul(7919));
            p.assign(anywhere(seed));
            p.x.assign(uLow.x);
            v.assign(vec3(uSpeed, 0, 0));
        });
    })().compute(COUNT);

    const material = new THREE.SpriteNodeMaterial({ transparent: true, depthWrite: false, blending: THREE.AdditiveBlending });
    material.positionNode = pos.toAttribute();
    // Blue in the open wind, warm where the model turns it aside; round soft dots.
    const turned = length(vel.toAttribute().sub(vec3(uSpeed, 0, 0))).div(uSpeed.mul(1.2)).clamp(0, 1);
    material.colorNode = mix(color(0x4a86e8), color(0xffb347), turned).mul(0.9);
    material.opacityNode = float(1).sub(smoothstep(0.15, 0.5, length(uv().sub(0.5))));
    material.scaleNode = uRadius.mul(0.0055);
    const particles = new THREE.Sprite(material);
    particles.count = COUNT;
    particles.frustumCulled = false;
    scene.add(sf.stage(particles));

    sf.renderer.compute(start);
    sf.onModel(() => { place(); sf.renderer.compute(start); });
    sf.onFrame((t, dt) => {
        uDt.value = Math.min(dt, 1 / 20);
        uFrame.value = (uFrame.value + 1) % 100000;
        sf.renderer.compute(step);
    });
    sf.duration = 10;
}
