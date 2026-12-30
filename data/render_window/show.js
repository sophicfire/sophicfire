// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-SHOW (docs/commands/render_window.md): one stop of a presentation as time goes on. The camera gets to the
// stop's view (a glide with easing, a cut, or a fade through black), then stays for `hold` seconds while something may
// move (a slow turn round the target, a slow walk towards it, the sun going round). Time comes from the frames (dt),
// so a video of a show is the same every time. Written here; no three.js needed for the timing itself.

export const ease = (x) => (x <= 0 ? 0 : x >= 1 ? 1 : x < 0.5 ? 4 * x * x * x : 1 - Math.pow(-2 * x + 2, 3) / 2);

const lerp = (a, b, k) => a + (b - a) * k;
const lerp3 = (a, b, k) => [lerp(a[0], b[0], k), lerp(a[1], b[1], k), lerp(a[2], b[2], k)];
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const len = (a) => Math.hypot(a[0], a[1], a[2]);

// The camera between two: the target moves straight, the eye keeps its distance and turns round the target (so a
// glide from one side of a building to the other goes round it, not through it), the angle eases.
export function between(from, to, k) {
    const e = ease(k);
    const target = lerp3(from.target, to.target, e);
    const a = sub(from.eye, from.target), b = sub(to.eye, to.target);
    const ra = len(a), rb = len(b);
    // directions as yaw (round the vertical) and pitch; the shorter way round
    const yawA = Math.atan2(a[0], a[2]), yawB = Math.atan2(b[0], b[2]);
    let dy = yawB - yawA;
    while (dy > Math.PI) dy -= 2 * Math.PI;
    while (dy < -Math.PI) dy += 2 * Math.PI;
    const pa = Math.asin(Math.max(-1, Math.min(1, a[1] / (ra || 1)))), pb = Math.asin(Math.max(-1, Math.min(1, b[1] / (rb || 1))));
    const yaw = yawA + dy * e, pitch = lerp(pa, pb, e);
    // the distance on a log scale: a far aerial to a near street view does not rush the last metres
    const r = Math.exp(lerp(Math.log(Math.max(ra, 1e-3)), Math.log(Math.max(rb, 1e-3)), e));
    const eye = [target[0] + r * Math.cos(pitch) * Math.sin(yaw), target[1] + r * Math.sin(pitch), target[2] + r * Math.cos(pitch) * Math.cos(yaw)];
    return { eye, target, fov: lerp(from.fov || 40, to.fov || 40, e) };
}

// One stop being shown. `stop`: {camera: {eye, target, fov}, transition, glide, hold, animate, sunPath}; `from`:
// the camera when it started. step(dt) gives {camera, fade (0 clear .. 1 black), sunK (0..1 through the hold, for the
// sun), phase ("move", "hold", "done"), captionAlpha}.
export function createStopPlayer(from, stop) {
    const glide = stop.transition === 'cut' ? 0 : Math.max(0, stop.glide ?? 2.5);
    const hold = Math.max(0, stop.hold ?? 4);
    let t = 0;
    const to = stop.camera;
    function at(time) {
        let camera, fade = 0, phase;
        if (time < glide) {
            phase = 'move';
            const k = time / glide;
            if (stop.transition === 'fade') {
                camera = k < 0.5 ? from : to;
                fade = k < 0.5 ? ease(k * 2) : 1 - ease((k - 0.5) * 2);
            } else camera = between(from, to, k);
        } else {
            phase = time >= glide + hold ? 'done' : 'hold';
            const h = hold > 0 ? Math.min(1, (time - glide) / hold) : 1;
            camera = moved(to, stop.animate, h);
        }
        const h = hold > 0 ? Math.max(0, Math.min(1, (time - glide) / hold)) : 1;
        // the caption comes in once the camera is there, and goes as the next one leaves
        const captionAlpha = time < glide ? 0 : Math.min(1, (time - glide) / 0.6);
        return { camera, fade, phase, sunK: h, captionAlpha, time };
    }
    return {
        get time() { return t; },
        get length() { return glide + hold; },
        step(dt) { t += Math.max(0, dt); return at(t); },
        at,
    };
}

// The way to the sun at k (0..1) of a stop's `path`: unit vectors at equal times of the day, one after another (the sun's
// own arc over the sky). One alone: the sun stays there.
export function sunOn(path, k) {
    const at = Math.max(0, Math.min(1, k)) * (path.length - 1), i = Math.min(Math.floor(at), path.length - 1);
    const d = i + 1 < path.length ? lerp3(path[i], path[i + 1], at - i) : path[i];
    const l = len(d) || 1;
    return [d[0] / l, d[1] / l, d[2] / l];
}

// While it stays: spin turns 20 degrees round the target, dolly walks a quarter of the way towards it.
export function moved(cam, animate, k) {
    if (animate === 'spin') {
        const a = sub(cam.eye, cam.target);
        const ang = (k - 0.5) * 20 * Math.PI / 180, c = Math.cos(ang), s = Math.sin(ang);
        return { eye: [cam.target[0] + a[0] * c + a[2] * s, cam.eye[1], cam.target[2] - a[0] * s + a[2] * c], target: cam.target, fov: cam.fov };
    }
    if (animate === 'dolly') {
        const a = sub(cam.target, cam.eye);
        const f = 0.25 * ease(k);
        const step = [a[0] * f, a[1] * f, a[2] * f];
        return { eye: [cam.eye[0] + step[0], cam.eye[1] + step[1], cam.eye[2] + step[2]], target: [cam.target[0] + step[0], cam.target[1] + step[1], cam.target[2] + step[2]], fov: cam.fov };
    }
    return cam;
}
