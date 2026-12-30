// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Built-in scene "Waterfront" (card THREE-RENDER, docs/commands/render_window.md): the Sky and the sun as in Daylight,
// and a moving, reflecting water surface (three.js's Water, its ripples from a normal map made here, so no picture file is
// needed). The model stands on a stone quay just above the water; set QUAY = false for a bridge or anything that should
// stand in the water itself. See Studio.js for everything sf gives.
import * as THREE from 'three';
import { Sky } from 'three/addons/objects/Sky.js';
import { Water } from 'three/addons/objects/Water.js';

export const name = 'Waterfront';

const TURNTABLE = false;    // true: the model turns once every sf.duration seconds
const QUAY = true;          // a stone platform under the model; false: the model stands in the water
const WATER = 0x1e4a55;     // the water's own colour (deep green blue)

// Ripples: a normal map from many small waves whose periods fit the tile (whole numbers of waves across), so it repeats
// without seams; directions and phases from a fixed seed, so every run and every video frame is the same.
function rippleNormals(size = 256) {
    let seed = 7;
    const rand = () => ((seed = (seed * 16807) % 2147483647) / 2147483647);
    const waves = [];
    for (let i = 0; i < 28; ++i) {
        const k = 2 + Math.floor(rand() * 22), a = rand() * Math.PI * 2;
        const kx = Math.round(k * Math.cos(a)), ky = Math.round(k * Math.sin(a));
        if (!kx && !ky) continue;
        waves.push([kx, ky, 1 / Math.hypot(kx, ky), rand() * Math.PI * 2]);
    }
    const data = new Uint8Array(size * size * 4);
    for (let y = 0; y < size; ++y)
        for (let x = 0; x < size; ++x) {
            let dx = 0, dy = 0;
            for (const [kx, ky, a, p] of waves) {
                const c = Math.cos(2 * Math.PI * (kx * x + ky * y) / size + p) * a;
                dx += c * kx; dy += c * ky;
            }
            const n = new THREE.Vector3(-dx * 0.035, -dy * 0.035, 1).normalize();
            const i = (y * size + x) * 4;
            data[i] = (n.x * 0.5 + 0.5) * 255; data[i + 1] = (n.y * 0.5 + 0.5) * 255; data[i + 2] = (n.z * 0.5 + 0.5) * 255; data[i + 3] = 255;
        }
    const tex = new THREE.DataTexture(data, size, size, THREE.RGBAFormat);
    tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
    tex.magFilter = THREE.LinearFilter;
    tex.minFilter = THREE.LinearMipmapLinearFilter;
    tex.generateMipmaps = true;
    tex.needsUpdate = true;
    return tex;
}

function makeSky() {
    const sky = new Sky();
    const u = sky.material.uniforms;
    u.turbidity.value = 4;
    u.rayleigh.value = 1.6;
    u.mieCoefficient.value = 0.005;
    u.mieDirectionalG.value = 0.85;
    u.cloudCoverage.value = 0.3;
    return sky;
}

export default function setup(sf) {
    const { scene, renderer } = sf;
    const sun = new THREE.Vector3();   // the sun as this scene shows it, kept with sf.sun by followSun below

    renderer.toneMappingExposure = 0.5;
    const sky = makeSky();
    scene.add(sf.stage(sky));

    const envScene = new THREE.Scene();
    const envSky = makeSky();
    envSky.material.uniforms.showSunDisc.value = 0;
    envSky.scale.setScalar(50);
    envScene.add(envSky);
    scene.environmentIntensity = 0.6;

    const light = new THREE.DirectionalLight(0xfff0d8, 3.0);
    light.castShadow = true;
    scene.add(light);
    sf.fitShadow(light, { direction: sun, radius: 3 });

    const water = new Water(new THREE.PlaneGeometry(1, 1), {
        textureWidth: 1024, textureHeight: 1024, waterNormals: rippleNormals(),
        sunDirection: new THREE.Vector3(), sunColor: 0xffffff, waterColor: WATER, distortionScale: 1.4, fog: false,
    });
    water.rotation.x = -Math.PI / 2;
    scene.add(sf.stage(water));

    let quay = null;
    if (QUAY) {
        quay = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial({ color: 0xd2c8b4, roughness: 0.9 }));
        quay.castShadow = true;
        quay.receiveShadow = true;
        scene.add(sf.stage(quay));
    }

    // The sun moves with the Sun settings, a presentation's stop and the sun going round there: the light and its shadow
    // (by `direction` above), the sky and the glitter on the water follow at once; the light all round, slower to make,
    // every 3 degrees and at the end.
    const lit = new THREE.Vector3();
    const followSun = (moving) => {
        // a little above the horizon at least, so a very low sun still lights something
        sun.copy(sf.sun);
        sun.y = Math.max(sun.y, 0.08);
        sun.normalize();
        sky.material.uniforms.sunPosition.value.copy(sun);
        envSky.material.uniforms.sunPosition.value.copy(sun);
        water.material.uniforms.sunDirection.value.copy(sun);
        if (!moving || sun.angleTo(lit) > 0.05) { sf.bakeEnvironment(envScene); lit.copy(sun); }
    };
    followSun(false);
    sf.onSun(followSun);

    const place = () => {
        const b = sf.bounds, r = sf.radius;
        const height = Math.max(b.max.y - b.min.y, 0.5);
        const level = QUAY ? b.min.y - Math.min(height * 0.06, 1.2) - 0.02 : b.min.y + height * 0.02;
        water.position.set(sf.center.x, level, sf.center.z);
        water.scale.set(r * 80, r * 80, 1);
        water.material.uniforms.size.value = THREE.MathUtils.clamp(12 / r, 0.15, 3);
        if (quay) {
            const w = (b.max.x - b.min.x) * 1.3 + r * 0.1, d = (b.max.z - b.min.z) * 1.3 + r * 0.1;
            const depth = (b.min.y - level) + height * 0.2;
            quay.scale.set(w, depth, d);
            quay.position.set(sf.center.x, b.min.y - depth / 2 - r * 0.0005, sf.center.z);
        }
    };
    place();
    sf.onModel(place);

    // Materials are automatic (three.js glass, metals, concrete, wood ... chosen from each object's building kind, the
    // words in its name or layer, its opacity and metallic; render_window op=materials shows which). To change some:
    //   sf.material('Glass', new THREE.MeshPhysicalMaterial({ color: 0xffffff, roughness: 0.02, transmission: 1, ior: 1.5, thickness: 0.012 }));
    //   sf.material({ kind: 'railing' }, sf.preset('brushed steel'));
    //   sf.material({ color: '#b87333' }, sf.preset('copper'));
    sf.duration = 12;
    sf.onFrame((t) => {
        water.material.uniforms.time.value = t * 0.6;
        sky.material.uniforms.time.value = t;
        if (TURNTABLE) sf.spin((2 * Math.PI * t) / sf.duration);
    });
}
