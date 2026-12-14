// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39E (docs/commands/batch39_plan.md): the creative library's reference and its examples (see CodeCreative.h). The
// examples are DNURBS's own patterns, made for this card: general methods (a flow field, circle packing, recursive
// subdivision, a noise terrain, a row of variations), not anyone's particular work.
#include "code/CodeCreative.h"

namespace dn::code {

QString creativeReference()
{
    return QStringLiteral(
        "Creative coding (p5 style) in run_code, the script.js node and Script Editor > JavaScript. Write a sketch as you "
        "would for a canvas; what it draws is real Sophicfire geometry (a circle is a circle, a bezier a bezier), made in one "
        "undo step. No browser: no pixels, mouse or per-frame draw(); setup() and draw() run once at the end when the "
        "sketch defines them. The functions are Sophicfire's own, named as p5 sketches name them.\n"
        "\n"
        "Where it draws: on the Top view's XY plane, in model units (mm), y up. createCanvas(w, h) makes the area 0..w x "
        "0..h with y going DOWN from its top-left corner, as on a canvas (the sketch then looks as it does in a browser). "
        "A third number (z) is taken by point, line, vertex, curveVertex, bezier, triangle, quad.\n"
        "\n"
        "Maths and random: noise(x, y, z) 0..1 (Perlin gradient noise, smooth), noiseSeed(n), noiseDetail(octaves, "
        "falloff); random() / random(max) / random(min, max) / random(list), randomSeed(n), randomGaussian(mean, sd), "
        "shuffle(list); map(v, a, b, c, d, within), lerp, constrain, dist, mag, norm, sq, fract, sqrt, pow, abs, floor, "
        "ceil, round, min, max, sin, cos, tan, atan2 ... (angleMode(DEGREES) or RADIANS), degrees, radians; PI, TWO_PI, "
        "HALF_PI, QUARTER_PI, TAU. Without randomSeed / noiseSeed a run differs each time (as in a browser); with them "
        "the same seed gives the same geometry, value for value.\n"
        "Vectors: createVector(x, y, z) with add, sub, mult, div, mag, magSq, dot, cross, dist, normalize, limit, setMag, "
        "heading, setHeading, rotate, angleBetween, lerp, copy, array; p5.Vector.fromAngle(a, len), random2D, random3D, "
        "add/sub/mult/div/dist/dot/cross/lerp(a, b, t). A vector is taken wherever dn takes a point.\n"
        "\n"
        "Drawing (each returns a shape; its .id / .ids are the objects, ready when read): point, line, circle(x, y, d), "
        "ellipse(x, y, w, h), arc(x, y, w, h, start, stop, OPEN | CHORD | PIE), rect(x, y, w, h, radius or four radii), "
        "square, triangle, quad, bezier(8 or 12 numbers), curve (Catmull-Rom piece); beginShape(kind) vertex(x, y, z) "
        "curveVertex bezierVertex quadraticVertex endShape(CLOSE): vertices give a polyline, curveVertex a smooth curve "
        "through the points (the first and last steer the ends; with CLOSE through all, closed), bezierVertex one cubic "
        "curve; kinds POINTS, LINES, TRIANGLES, TRIANGLE_STRIP, TRIANGLE_FAN, QUADS, QUAD_STRIP give one shape each. "
        "rectMode / ellipseMode (CORNER, CENTER, RADIUS, CORNERS) as usual.\n"
        "Transforms: push(), pop(), translate(x, y, z), rotate(a) (round z; rotate(a, axis)), rotateX, rotateY, rotateZ, "
        "scale(s) / scale(x, y, z), shearX, shearY, applyMatrix(a, b, c, d, e, f), resetMatrix(); getMatrix() reads it. "
        "push / pop also keep the style.\n"
        "Style: stroke(colour) is the object's colour (grey, r g b, '#hex', a name like 'steelblue', color(...), "
        "colorMode(HSB, ...)); no stroke() keeps the layer's colour. fill(colour) makes every closed shape drawn after it "
        "a flat surface too (fill is OFF until fill() is called); noStroke() with fill keeps only the surface. "
        "strokeWeight(w) is the object's print width in mm, and pipe() without a radius uses half of it. layer('name') puts "
        "what follows on that layer (made when missing; 'A::B' a sublayer). lerpColor, red, green, blue, alpha.\n"
        "\n"
        "2D to 3D (each works on the shapes given, or on everything drawn since the last of these steps):\n"
        "- extrude(h, shapes?, {keep}) straight up h (along the drawing's z): closed shapes become capped solids, open "
        "ones walls; the curve is replaced unless keep: true. extrude([x, y, z], ...) along a vector.\n"
        "- pipe(r, shapes?, {cap: 'flat' | 'round' | 'none', keep}) a round solid along each curve.\n"
        "- lift(fn, shapes?) raises each point by fn(x, y, z) in model units (lift(z => 10) or lift((x, y) => 40 * "
        "noise(x / 100, y / 100))); a circle moves as a whole. Before the shapes' ids are read.\n"
        "- loft(shapes, {style, closed}) a surface through curves in order (dn.loft).\n"
        "- heightField(fn, {x, y, w, h, nx, ny, surface}) a mesh (or with surface: true, a surface whose control points "
        "are the heights) over the area, z = fn(x, y).\n"
        "- drawn() every shape drawn so far.\n"
        "Every result can go on to dn: dn.fillet, dn.union, dn.array, dn.move ... take shapes and their lists.\n"
        "\n"
        "Fast: shapes are made in batches (a few thousand per call); 5000 lines take about a second. A script stops at "
        "max_objects (run_code's default 5000; the Script Editor allows 50000).\n"
        "Not there: pixels and images, text, mouse and keys, frame animation, beginContour (draw holes as shapes of "
        "their own). Sketch.js examples from the web usually run after dropping what uses those.\n"
        "Examples: Script Editor > Examples, or get_guide topic=creative.");
}

const std::vector<CreativeExample>& creativeExamples()
{
    static const std::vector<CreativeExample> list = {
        {"flow_field", "Flow field, piped into a sculpture",
         R"JS(// Flow field: points follow the angle of a noise field. Each path is a curve through its
// points, raised a little by the same noise, then piped into a sculpture.
randomSeed(7);
noiseSeed(7);
createCanvas(400, 400);
stroke('steelblue');
const zoom = 0.006, steps = 36, step = 7;
for (let i = 0; i < 140; i++) {
  let x = random(width), y = random(height);
  beginShape();
  for (let s = 0; s < steps; s++) {
    // Every third step is a point of the curve, raised by the noise.
    if (s % 3 === 0) curveVertex(x, y, 50 * noise(x * zoom, y * zoom, 3));
    const a = noise(x * zoom, y * zoom) * TWO_PI * 2;
    x += cos(a) * step;
    y += sin(a) * step;
  }
  endShape();
}
pipe(1.6);
)JS"},
        {"circle_packing", "Circle packing, extruded into a relief",
         R"JS(// Circles that do not overlap: try a place, grow the circle until it meets
// a neighbour or the edge, keep it when it is big enough. Then each one is
// extruded, the bigger ones higher, into a relief.
randomSeed(21);
createCanvas(300, 200);
const circles = [];
for (let tries = 0; tries < 6000 && circles.length < 350; tries++) {
  const x = random(width), y = random(height);
  let r = min(x, y, width - x, height - y, 24);
  for (const c of circles) r = min(r, dist(x, y, c.x, c.y) - c.r - 1.5);
  if (r >= 2) circles.push({x, y, r});
}
const warm = color('#e07a5f'), cool = color('#3d405b');
for (const c of circles) {
  stroke(lerpColor(warm, cool, c.r / 24));
  extrude(2 + c.r * 0.8, circle(c.x, c.y, c.r * 2));
}
print(circles.length + ' circles');
)JS"},
        {"subdivision_city", "Recursive subdivision, extruded by level into city blocks",
         R"JS(// Split a rectangle in two, again and again, at random places; stop at random
// depths. Each piece becomes a block, set back from its neighbours and
// extruded: the deeper the split, the taller and the darker it is.
randomSeed(4);
noiseSeed(4);
createCanvas(400, 400);
function split(x, y, w, h, depth) {
  const stop = depth === 0 || w < 24 || h < 24 || (depth < 5 && random() < 0.2);
  if (stop) {
    const level = 8 - depth, gap = 2;
    layer('blocks::level ' + level);
    stroke(230 - level * 25);
    const block = rect(x + gap, y + gap, w - 2 * gap, h - 2 * gap, 2);
    extrude(6 + level * 10 + 30 * noise(x * 0.01, y * 0.01), block);
    return;
  }
  if (w > h ? random() < 0.85 : random() < 0.15) {
    const k = w * random(0.3, 0.7);
    split(x, y, k, h, depth - 1);
    split(x + k, y, w - k, h, depth - 1);
  } else {
    const k = h * random(0.3, 0.7);
    split(x, y, w, k, depth - 1);
    split(x, y + k, w, h - k, depth - 1);
  }
}
split(0, 0, width, height, 8);
)JS"},
        {"noise_terrain", "Noise terrain, as a mesh and as a surface",
         R"JS(// A terrain from layered noise, made twice: a mesh of 80 x 80 cells, and next
// to it a smooth surface whose control points are the same heights.
noiseSeed(11);
noiseDetail(5, 0.5);
const ground = (x, y) => 70 * noise(x * 0.007, y * 0.007);
stroke('olivedrab');
heightField(ground, {x: 0, y: 0, w: 400, h: 400, nx: 80});
stroke('sienna');
heightField(ground, {x: 460, y: 0, w: 400, h: 400, nx: 24, surface: true});
)JS"},
        {"variations_along_curve", "A row of variations along a curve",
         R"JS(// A wave, then a tile at each of 40 places along it: each one turned to the
// wave's direction, sized by noise, twisted a little more than the last and
// extruded higher, its colour shifting from teal to coral.
noiseSeed(3);
const n = 40;
const path = t => createVector(t * 500, 90 * sin(t * TWO_PI * 1.2));
stroke(60);
beginShape();
for (let i = -1; i <= n + 1; i++) { const p = path(i / n); curveVertex(p.x, p.y); }
endShape();
const from = color('teal'), to = color('coral');
for (let i = 0; i <= n; i++) {
  const t = i / n, p = path(t), q = path(t + 0.001);
  const s = map(noise(t * 3), 0, 1, 6, 34);
  push();
  translate(p.x, p.y);
  rotate(atan2(q.y - p.y, q.x - p.x) + t * PI);
  stroke(lerpColor(from, to, t));
  extrude(5 + 40 * t, rect(-s / 2, -s / 4, s, s / 2, s / 8));
  pop();
}
)JS"},
    };
    return list;
}

}  // namespace dn::code
