// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Built-in scene "Night" (card THREE-MAT3, docs/commands/render_window.md): a deep blue night sky with a faint glow on
// the horizon, stars and a moon, a little cool moonlight with its shadow, little light all round. Buildings glow from
// inside: their glass is lit warm, window by window (some rooms dark, each a little different, the same every time).
// Objects named or layered as lights (lamp, light, LED, Luce, 灯 ...) glow, and the biggest few of them light their
// surroundings. Bloom (three.js's UnrealBloomPass) makes the bright things shine, in pictures and videos too.
// See Studio.js for everything sf gives.
import * as THREE from 'three';
import { EffectComposer } from 'three/addons/postprocessing/EffectComposer.js';
import { RenderPass } from 'three/addons/postprocessing/RenderPass.js';
import { UnrealBloomPass } from 'three/addons/postprocessing/UnrealBloomPass.js';
import { OutputPass } from 'three/addons/postprocessing/OutputPass.js';

export const name = 'Night';

const LIT_WINDOWS = 0.55;   // the share of windows lit from inside
const GLOW = 0.75;          // how bright a lit window is
const LAMPS = 8;            // at most this many lights become real point lights (the rest only glow)
const BLOOM = 0.35;         // the bloom's strength (0: none)
const WET = false;          // true: the ground is wet and glossy (lights shine in it)
const TURNTABLE = false;

// The sky: a vertical gradient (deep navy overhead, a dusky glow at the horizon), stars and a moon; equirectangular.
function nightSky() {
    const w = 2048, h = 1024, c = document.createElement('canvas');
    c.width = w; c.height = h;
    const g = c.getContext('2d');
    const grad = g.createLinearGradient(0, 0, 0, h);
    grad.addColorStop(0, '#02040c');
    grad.addColorStop(0.3, '#060c22');
    grad.addColorStop(0.46, '#16213f');
    grad.addColorStop(0.5, '#2c2c48');     // the horizon: the last of the dusk, the town's glow
    grad.addColorStop(0.53, '#14141c');
    grad.addColorStop(1, '#060607');
    g.fillStyle = grad;
    g.fillRect(0, 0, w, h);
    let s = 7;
    const rand = () => ((s = (s * 16807) % 2147483647) / 2147483647);
    for (let i = 0; i < 1600; ++i) {
        const y = Math.pow(rand(), 1.6) * h * 0.46, b = 0.35 + 0.65 * rand() * rand();
        g.fillStyle = `rgba(230, 236, 255, ${b})`;
        g.fillRect(rand() * w, y, rand() < 0.08 ? 2 : 1, rand() < 0.08 ? 2 : 1);
    }
    // The moon, high in the south-east.
    const mx = w * 0.62, my = h * 0.2;
    const halo = g.createRadialGradient(mx, my, 0, mx, my, 90);
    halo.addColorStop(0, 'rgba(200, 215, 255, 0.35)');
    halo.addColorStop(1, 'rgba(200, 215, 255, 0)');
    g.fillStyle = halo;
    g.fillRect(mx - 90, my - 90, 180, 180);
    g.fillStyle = '#f2f4ff';
    g.beginPath(); g.arc(mx, my, 9, 0, 2 * Math.PI); g.fill();
    const t = new THREE.CanvasTexture(c);
    t.mapping = THREE.EquirectangularReflectionMapping;
    t.colorSpace = THREE.SRGBColorSpace;
    return t;
}

// Glass lit from inside, room by room: each glass object split into storeys (its own height in ~3.4 m floors; a lower
// pane is one storey) and bays along its surface (~BAY m), each lit or dark, warm, a little different from its
// neighbours, from a hash of the object, storey and bay: the same in every frame and every picture. A window that is its
// own object is one room. (sf.surfaceCells gives the shader each vertex's object, height and distance along the surface.)
const STOREY = 3.4, BAY = 4.5;
const GLOW_VARY = 'varying vec4 vNightCell;\n';
function lightFromInside(m) {
    if (!m || m.userData.sfNight) return;
    m.userData.sfNight = true;
    const before = m.onBeforeCompile, key = m.customProgramCacheKey;
    m.onBeforeCompile = (shader, r) => {
        if (before) before.call(m, shader, r);
        if (!shader.fragmentShader.includes('#include <emissivemap_fragment>')) return;
        shader.uniforms.uNightGlow = { value: GLOW };
        shader.uniforms.uNightLit = { value: LIT_WINDOWS };
        shader.vertexShader = 'attribute vec4 sfCell;\n' + GLOW_VARY + shader.vertexShader.replace('#include <project_vertex>',
            '#include <project_vertex>\nvNightCell = sfCell;');
        shader.fragmentShader = GLOW_VARY + 'uniform float uNightGlow;\nuniform float uNightLit;\n' + shader.fragmentShader.replace(
            '#include <emissivemap_fragment>',
            `#include <emissivemap_fragment>
            {
                float storeys = max(1.0, floor(vNightCell.z / ${STOREY.toFixed(2)} + 0.35));
                float storey = min(storeys - 1.0, floor(vNightCell.y / max(vNightCell.z, 1e-3) * storeys));
                float bay = floor(vNightCell.w / ${BAY.toFixed(2)});
                vec3 cell = vec3(vNightCell.x * 977.0, storey, bay);
                float h1 = fract(sin(dot(cell, vec3(12.9898, 78.233, 37.719))) * 43758.5453);
                float h2 = fract(sin(dot(cell, vec3(39.346, 11.135, 83.155))) * 24634.6345);
                vec3 warm = mix(vec3(1.0, 0.5, 0.18), vec3(1.0, 0.68, 0.36), h2);
                if (h2 > 0.93) warm = vec3(0.75, 0.85, 1.0);        // now and then a cool, office-lit room
                float lit = step(h1, uNightLit) * (0.45 + 0.8 * h2);
                totalEmissiveRadiance += warm * lit * uNightGlow;
            }`);
    };
    m.customProgramCacheKey = () => 'sfnight2' + (key ? key.call(m) : '');
    m.needsUpdate = true;
}

const isGlass = (m) => !!m && (m.transmission > 0 || (m.transparent && m.opacity < 0.9 && !m.emissiveMap));
const glows = (m) => !!m && m.emissive && m.emissiveIntensity > 0 && m.emissive.getHex() !== 0;
const LAMP_WORDS = /(^|[^a-z])(lamp|lamps|light|lights|led|leds|luce|luci|neon|lantern|lumiere|licht|luz)([^a-z]|$)|灯/i;

export default function setup(sf) {
    const { scene, renderer } = sf;
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1.15;

    const sky = nightSky();
    scene.background = sky;
    // The night's light all round: the same sky, dim.
    const pmrem = new THREE.PMREMGenerator(renderer);
    scene.environment = pmrem.fromEquirectangular(sky).texture;
    pmrem.dispose();
    scene.environmentIntensity = 0.35;
    scene.add(new THREE.HemisphereLight(0x22304f, 0x07070a, 0.35));

    // The moon: faint, cool, its shadow soft.
    const moon = new THREE.DirectionalLight(0x9fb6ff, 0.45);
    moon.castShadow = true;
    scene.add(moon);
    sf.fitShadow(moon, { direction: new THREE.Vector3(0.35, 0.75, 0.55), radius: 4 });

    const ground = new THREE.Mesh(new THREE.CircleGeometry(1, 96),
        new THREE.MeshStandardMaterial({ color: 0x4a5266, roughness: WET ? 0.14 : 0.88, metalness: WET ? 0.25 : 0 }));
    ground.rotation.x = -Math.PI / 2;
    ground.receiveShadow = true;
    scene.add(sf.stage(ground));

    // Lights: what glows a little brighter; the biggest few also real point lights where they are.
    const lamps = [];
    const placeLamps = () => {
        for (const l of lamps) { scene.remove(l); l.dispose(); }
        lamps.length = 0;
        const found = sf.objectsOn((i) => LAMP_WORDS.test(`${i.name || ''} ${i.layer || ''}`))
            .map((o) => ({ o, size: o.box.getSize(new THREE.Vector3()).length() }))
            .sort((a, b) => b.size - a.size).slice(0, LAMPS);
        for (const { o, size } of found) {
            const p = new THREE.PointLight(0xffc98a, 1, Math.max(4, Math.min(sf.radius * 0.4, size * 6 + 6)), 2);
            p.intensity = 4 + Math.min(20, size * 2);   // candela-like: a lamp, a light strip, a lit sign
            o.box.getCenter(p.position);
            scene.add(p);
            lamps.push(p);
        }
    };
    const dress = () => {
        sf.model.traverse((o) => {
            if (!o.isMesh) return;
            const m = o.material;
            if (isGlass(m)) { sf.surfaceCells(m); lightFromInside(m); }
            else if (glows(m) && !m.userData.sfNightLamp) { m.userData.sfNightLamp = true; m.emissiveIntensity *= 2; }
        });
    };
    const place = () => {
        ground.position.set(sf.center.x, sf.bounds.min.y - sf.radius * 0.0005, sf.center.z);
        ground.scale.setScalar(sf.radius * 60);
        scene.fog = new THREE.FogExp2(0x0a0d18, 0.35 / Math.max(sf.radius * 20, 1));
        dress();
        placeLamps();
    };
    place();
    sf.onModel(place);

    // Bloom: the scene drawn into the composer, the bright parts spread, then tone mapping and colour (OutputPass).
    const composer = new EffectComposer(renderer);
    composer.addPass(new RenderPass(scene, sf.camera));
    const bloom = new UnrealBloomPass(new THREE.Vector2(256, 256), BLOOM, 0.35, 0.9);
    composer.addPass(bloom);
    composer.addPass(new OutputPass());
    const size = new THREE.Vector2();
    let last = '';
    sf.onRender((camera) => {
        if (BLOOM <= 0) { renderer.render(scene, camera); return; }
        renderer.getSize(size);
        const pr = renderer.getPixelRatio(), now = `${size.x}x${size.y}@${pr}`;
        if (now !== last) {
            last = now;
            composer.setPixelRatio(pr);
            composer.setSize(size.x, size.y);
            bloom.resolution.set(size.x * pr * 0.5, size.y * pr * 0.5);   // half size: cheaper, softer
        }
        composer.passes[0].camera = camera;
        composer.render();
    });

    // Materials are automatic as in the other scenes; glass glows from inside here. To change some:
    //   sf.material('Facade::Glass', sf.preset('reflective glass'));
    //   sf.material({ layer: 'Lights' }, sf.preset('warm light'));
    sf.duration = 12;
    sf.onFrame((t) => {
        dress();   // materials the scene's own sf.material calls (or a change) brought in since
        if (TURNTABLE) sf.spin((2 * Math.PI * t) / sf.duration);
    });
}
