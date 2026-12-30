// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Built-in scene "Studio" (card THREE-RENDER, docs/commands/render_window.md): the model on a white seamless background,
// soft light all round from a room-like environment, one key light with a soft shadow, the shadow caught by an invisible
// floor. A scene is an ES module whose default export is setup(sf); this file is also an example for AI clients
// (get_guide topic=render_window).
//
// What sf gives (metres, Y up):
//   sf.scene, sf.camera, sf.renderer   three.js's own objects (the renderer: ACES tone mapping, sRGB, shadows on)
//   sf.model                           a Group with the model (merged by material); sf.bounds its Box3,
//                                      sf.center and sf.radius its middle and size
//   sf.sun                             a unit Vector3 toward the document's sun (as the viewport's Shadows)
//   sf.onSun(moving => ...)            called when sf.sun changed (the Sun settings, a presentation's stop); a scene that
//                                      copies sf.sun once stays with that sun. sf.bakeEnvironment(scene) draws a sky into
//                                      the light all round again. Both as Daylight does it
//   sf.onFrame((t, dt) => ...)         called before each frame; t in seconds, 0 .. sf.duration, the same in videos
//   sf.duration                        the animation's length in seconds (videos use it)
//   sf.fitShadow(light, {direction})   puts a directional light round the model and fits its shadow to it
//   sf.spin(angle)                     turns the model about its vertical middle line (a turntable)
//   sf.onModel(sf => ...)              called again whenever the model changes
//   sf.stage(object)                   marks a ground, a backdrop, water ... as the scene's staging (returns it). Other
//                                      meshes the scene adds are forms the model lacks: Sophicfire offers to add them
//                                      to the model. Forms the user asked for belong in the model (run_code), not here.
import * as THREE from 'three';
import { RoomEnvironment } from 'three/addons/environments/RoomEnvironment.js';

export const name = 'Studio';

const TURNTABLE = false;   // true: the model turns once every sf.duration seconds
const BACKGROUND = 0xf4f4f2;

export default function setup(sf) {
    const { scene, renderer } = sf;
    scene.background = new THREE.Color(BACKGROUND);
    // Neutral tone mapping keeps the white background white through glass (ACES would grey what glass lets through).
    renderer.toneMapping = THREE.NeutralToneMapping;

    // Soft light from every side: a neutral room, blurred into an environment map.
    const pmrem = new THREE.PMREMGenerator(renderer);
    scene.environment = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
    scene.environmentIntensity = 0.55;
    pmrem.dispose();

    // The key light, high at the front left, with a soft shadow.
    const key = new THREE.DirectionalLight(0xffffff, 2.4);
    key.castShadow = true;
    scene.add(key);
    sf.fitShadow(key, { direction: new THREE.Vector3(-0.55, 1.0, 0.65), radius: 6 });

    // A floor that shows only the shadow: the background stays seamless.
    const floor = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), new THREE.ShadowMaterial({ opacity: 0.22 }));
    floor.rotation.x = -Math.PI / 2;
    floor.receiveShadow = true;
    scene.add(sf.stage(floor));
    const place = () => {
        floor.position.set(sf.center.x, sf.bounds.min.y - sf.radius * 0.0005, sf.center.z);
        floor.scale.setScalar(sf.radius * 12);
    };
    place();
    sf.onModel(place);

    // Materials are automatic (three.js glass, metals, concrete, wood ... chosen from each object's building kind, the
    // words in its name or layer, its opacity and metallic; render_window op=materials shows which). To change some:
    //   sf.material('Glass', new THREE.MeshPhysicalMaterial({ color: 0xffffff, roughness: 0.02, transmission: 1, ior: 1.5, thickness: 0.012 }));
    //   sf.material({ kind: 'railing' }, sf.preset('brushed steel'));
    //   sf.material({ color: '#b87333' }, sf.preset('copper'));
    sf.duration = 12;
    if (TURNTABLE) sf.onFrame((t) => sf.spin((2 * Math.PI * t) / sf.duration));
}
