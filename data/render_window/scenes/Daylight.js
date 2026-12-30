// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Built-in scene "Daylight" (card THREE-RENDER, docs/commands/render_window.md): three.js's physical Sky, the sun put
// where the document's sun is (sf.sun: the same direction as the viewport's Shadows), its shadow on a wide ground, a
// little haze toward the horizon. See Studio.js for everything sf gives.
import * as THREE from 'three';
import { Sky } from 'three/addons/objects/Sky.js';

export const name = 'Daylight';

const TURNTABLE = false;      // true: the model turns once every sf.duration seconds
const GROUND = 0xc9c2b0;      // pale sandstone paving
const CLOUDS = 0.25;          // 0: a clear sky

function makeSky() {
    const sky = new Sky();
    const u = sky.material.uniforms;
    u.turbidity.value = 3.2;
    u.rayleigh.value = 1.4;
    u.mieCoefficient.value = 0.004;
    u.mieDirectionalG.value = 0.82;
    u.cloudCoverage.value = CLOUDS;
    return sky;
}

export default function setup(sf) {
    const { scene, renderer } = sf;
    const sun = new THREE.Vector3();   // the sun as this scene shows it, kept with sf.sun by followSun below

    renderer.toneMappingExposure = 0.8;
    const sky = makeSky();      // kept round the camera and inside the far plane by the page
    scene.add(sf.stage(sky));

    // The sky's light on every surface: the same sky, small, turned into an environment map.
    const envScene = new THREE.Scene();
    const envSky = makeSky();
    envSky.material.uniforms.showSunDisc.value = 0;
    envSky.scale.setScalar(50);
    envScene.add(envSky);
    scene.environmentIntensity = 0.3;   // the sky's blue only tints: most light is the sun's and the ground's bounce
    scene.add(new THREE.HemisphereLight(0xe4ecf4, 0xb9ab8e, 0.7));

    const light = new THREE.DirectionalLight(0xfff0d8, 3.4);
    light.castShadow = true;
    scene.add(light);
    sf.fitShadow(light, { direction: sun, radius: 3 });

    const ground = new THREE.Mesh(new THREE.CircleGeometry(1, 96), new THREE.MeshStandardMaterial({ color: GROUND, roughness: 0.95 }));
    ground.rotation.x = -Math.PI / 2;
    ground.receiveShadow = true;
    scene.add(sf.stage(ground));

    // The sun moves with the Sun settings, a presentation's stop and the sun going round there: the light and its shadow
    // (by `direction` above) and the sky follow at once; the light all round, slower to make, every 3 degrees and at the
    // end.
    const lit = new THREE.Vector3();
    const followSun = (moving) => {
        // a little above the horizon at least, so a very low sun still lights something
        sun.copy(sf.sun);
        sun.y = Math.max(sun.y, 0.08);
        sun.normalize();
        sky.material.uniforms.sunPosition.value.copy(sun);
        envSky.material.uniforms.sunPosition.value.copy(sun);
        if (!moving || sun.angleTo(lit) > 0.05) { sf.bakeEnvironment(envScene); lit.copy(sun); }
    };
    followSun(false);
    sf.onSun(followSun);

    const place = () => {
        ground.position.set(sf.center.x, sf.bounds.min.y - sf.radius * 0.0005, sf.center.z);
        ground.scale.setScalar(sf.radius * 60);
        scene.fog = new THREE.Fog(0xdde4ea, sf.radius * 10, sf.radius * 55);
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
        sky.material.uniforms.time.value = t;   // the clouds drift, the same way in every video frame
        if (TURNTABLE) sf.spin((2 * Math.PI * t) / sf.duration);
    });
}
