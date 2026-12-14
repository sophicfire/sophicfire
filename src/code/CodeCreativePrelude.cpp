// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39E (docs/commands/batch39_plan.md): the creative library's JavaScript (see CodeCreative.h). Written for DNURBS:
// the function names and how they are called follow the habits of p5-style sketches, so a sketch moves over with few
// changes; nothing of p5.js (or Processing) is used. The noise is gradient noise as Ken Perlin published it (a hashed
// lattice of gradients, blended with the quintic fade 6t^5 - 15t^4 + 10t^3), the random numbers Marsaglia's xorshift.
#include "code/CodeCreative.h"

#include <QRegularExpression>

namespace dn::code {

const char* creativePrelude()
{
    return R"DNJS(
(function (global) {
'use strict';
var H = global.__dnCreativeHost, dn = global.dn;
delete global.__dnCreativeHost;

function put(name, value) { global[name] = value; }
function hide(name, value) { Object.defineProperty(global, name, { value: value, writable: false, enumerable: false, configurable: false }); }
function num(n, what) {
  if (typeof n !== 'number' || !isFinite(n)) throw new Error((what || 'a number') + ' is a number; got ' + JSON.stringify(n));
  return n;
}

// ---- constants
var PI = Math.PI, TWO_PI = 2 * Math.PI;
var K = {
  PI: PI, TWO_PI: TWO_PI, TAU: TWO_PI, HALF_PI: PI / 2, QUARTER_PI: PI / 4,
  CLOSE: 'close', OPEN: 'open', CHORD: 'chord', PIE: 'pie',
  CENTER: 'center', CORNER: 'corner', CORNERS: 'corners', RADIUS: 'radius',
  RGB: 'rgb', HSB: 'hsb', HSL: 'hsl', DEGREES: 'degrees', RADIANS: 'radians',
  POINTS: 'points', LINES: 'lines', TRIANGLES: 'triangles', TRIANGLE_FAN: 'triangle_fan', TRIANGLE_STRIP: 'triangle_strip',
  QUADS: 'quads', QUAD_STRIP: 'quad_strip', TESS: 'tess', WEBGL: 'webgl', P2D: 'p2d',
  ROUND: 'round', SQUARE: 'square', PROJECT: 'project', MITER: 'miter', BEVEL: 'bevel'
};
Object.keys(K).forEach(function (k) { put(k, K[k]); });

// ---- the drawing state: transform (4 x 4, rows), style, the shape being built
function ident() { return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; }
function mul(a, b) {
  var r = new Array(16);
  for (var i = 0; i < 4; i++)
    for (var j = 0; j < 4; j++)
      r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
  return r;
}
var S = {
  m: ident(), base: ident(), stack: [],
  stroke: null, strokeOn: true, fill: null, fillOn: false, weight: 0, layer: '',
  rectMode: K.CORNER, ellipseMode: K.CENTER, deg: false,
  cmode: K.RGB, cmax: [255, 255, 255, 255],
  shape: null
};
var pending = [], all = [], since = 0, t0 = Date.now();

function T(x, y, z) {
  var m = S.m; z = z || 0;
  return [m[0] * x + m[1] * y + m[2] * z + m[3], m[4] * x + m[5] * y + m[6] * z + m[7], m[8] * x + m[9] * y + m[10] * z + m[11]];
}
function TV(x, y, z) {
  var m = S.m; z = z || 0;
  return [m[0] * x + m[1] * y + m[2] * z, m[4] * x + m[5] * y + m[6] * z, m[8] * x + m[9] * y + m[10] * z];
}
function ang(a) { return S.deg ? a * PI / 180 : a; }
function unang(a) { return S.deg ? a * 180 / PI : a; }

put('width', 100);
put('height', 100);
put('frameCount', 0);
put('createCanvas', function (w, h) {
  // The canvas's corner (0, 0) is at the model's (0, h) and y goes down, as on a canvas: a sketch comes out the way it
  // looks in a browser, drawn on the Top view. Without createCanvas, x and y are the model's own (y up).
  put('width', num(w, 'width'));
  put('height', h === undefined ? w : num(h, 'height'));
  S.base = [1, 0, 0, 0, 0, -1, 0, global.height, 0, 0, 1, 0, 0, 0, 0, 1];
  S.m = S.base.slice();
  return { width: global.width, height: global.height };
});
put('resizeCanvas', function (w, h) { return global.createCanvas(w, h); });
['background', 'clear', 'noLoop', 'loop', 'redraw', 'frameRate', 'smooth', 'noSmooth', 'strokeCap', 'strokeJoin', 'blendMode',
 'pixelDensity', 'describe', 'cursor', 'noCursor', 'textSize', 'textAlign', 'textFont', 'erase', 'noErase', 'imageMode', 'tint', 'noTint'
].forEach(function (n) { put(n, function () {}); });
put('millis', function () { return Date.now() - t0; });

// ---- maths
put('abs', Math.abs); put('ceil', Math.ceil); put('floor', Math.floor); put('sqrt', Math.sqrt); put('pow', Math.pow);
put('exp', Math.exp); put('log', Math.log);
put('round', function (n, d) { if (!d) return Math.round(n); var f = Math.pow(10, d); return Math.round(n * f) / f; });
put('min', function () { var a = arguments.length === 1 && Array.isArray(arguments[0]) ? arguments[0] : arguments; return Math.min.apply(null, a); });
put('max', function () { var a = arguments.length === 1 && Array.isArray(arguments[0]) ? arguments[0] : arguments; return Math.max.apply(null, a); });
put('sq', function (n) { return n * n; });
put('fract', function (n) { return n - Math.floor(n); });
put('sin', function (a) { return Math.sin(ang(a)); });
put('cos', function (a) { return Math.cos(ang(a)); });
put('tan', function (a) { return Math.tan(ang(a)); });
put('asin', function (n) { return unang(Math.asin(n)); });
put('acos', function (n) { return unang(Math.acos(n)); });
put('atan', function (n) { return unang(Math.atan(n)); });
put('atan2', function (y, x) { return unang(Math.atan2(y, x)); });
put('degrees', function (r) { return r * 180 / PI; });
put('radians', function (d) { return d * PI / 180; });
put('angleMode', function (m) { if (m === undefined) return S.deg ? K.DEGREES : K.RADIANS; S.deg = m === K.DEGREES; });
function lerp(a, b, t) { return a + (b - a) * t; }
function constrain(n, lo, hi) { return Math.max(Math.min(n, hi), lo); }
put('lerp', lerp);
put('constrain', constrain);
put('map', function (v, a, b, c, d, within) {
  var r = c + (v - a) / (b - a) * (d - c);
  if (!within) return r;
  return c < d ? constrain(r, c, d) : constrain(r, d, c);
});
put('norm', function (v, a, b) { return (v - a) / (b - a); });
put('dist', function () {
  var a = arguments;
  if (a.length === 4) return Math.hypot(a[2] - a[0], a[3] - a[1]);
  if (a.length === 6) return Math.hypot(a[3] - a[0], a[4] - a[1], a[5] - a[2]);
  throw new Error('dist(x1, y1, x2, y2) or dist(x1, y1, z1, x2, y2, z2)');
});
put('mag', function (x, y, z) { return Math.hypot(x, y, z || 0); });

// ---- random numbers: xorshift (Marsaglia), seeded; unseeded runs differ, as in a browser
var rs = 1, spare = null;
function seedOf(s) {
  var h = (Math.floor(num(Number(s), 'the seed')) ^ 0x2545F491) >>> 0;
  h = Math.imul(h ^ (h >>> 16), 0x45d9f3b) >>> 0;
  h = Math.imul(h ^ (h >>> 16), 0x45d9f3b) >>> 0;
  h = (h ^ (h >>> 16)) >>> 0;
  return h || 0x1234567;
}
function next() { rs ^= rs << 13; rs >>>= 0; rs ^= rs >>> 17; rs ^= rs << 5; rs >>>= 0; return rs; }
function rnd() { return next() / 4294967296; }
function randomSeed(s) { rs = seedOf(s); spare = null; for (var i = 0; i < 8; i++) next(); }
randomSeed(Math.floor(Math.random() * 4294967295));
put('randomSeed', randomSeed);
put('random', function (a, b) {
  if (a === undefined) return rnd();
  if (Array.isArray(a)) return a[Math.floor(rnd() * a.length)];
  if (b === undefined) return rnd() * a;
  if (a > b) { var t = a; a = b; b = t; }
  return a + rnd() * (b - a);
});
put('randomGaussian', function (mean, sd) {
  mean = mean === undefined ? 0 : mean; sd = sd === undefined ? 1 : sd;
  var z;
  if (spare !== null) { z = spare; spare = null; }
  else {
    var u = 0, v = 0;
    while (u <= 1e-12) u = rnd();
    v = rnd();
    var r = Math.sqrt(-2 * Math.log(u));
    z = r * Math.cos(TWO_PI * v);
    spare = r * Math.sin(TWO_PI * v);
  }
  return mean + z * sd;
});
put('shuffle', function (arr, modify) {
  var a = modify ? arr : arr.slice();
  for (var i = a.length - 1; i > 0; i--) { var j = Math.floor(rnd() * (i + 1)); var t = a[i]; a[i] = a[j]; a[j] = t; }
  return a;
});

// ---- noise: Perlin's gradient noise in 3D, octaves summed and scaled to 0 .. 1
var perm = new Array(512), octaves = 4, falloff = 0.5;
function noiseSeed(s) {
  var keep = rs;
  rs = seedOf(s); for (var w = 0; w < 8; w++) next();
  var p = [];
  for (var i = 0; i < 256; i++) p.push(i);
  for (var k = 255; k > 0; k--) { var j = next() % (k + 1); var t = p[k]; p[k] = p[j]; p[j] = t; }
  for (var n = 0; n < 512; n++) perm[n] = p[n & 255];
  rs = keep;
}
noiseSeed(Math.floor(Math.random() * 4294967295));
function fade(t) { return t * t * t * (t * (t * 6 - 15) + 10); }
function grad(h, x, y, z) {
  // Twelve directions to the edges' middles of a cube (four repeated), as the method describes.
  switch (h & 15) {
    case 0: return x + y; case 1: return -x + y; case 2: return x - y; case 3: return -x - y;
    case 4: return x + z; case 5: return -x + z; case 6: return x - z; case 7: return -x - z;
    case 8: return y + z; case 9: return -y + z; case 10: return y - z; case 11: return -y - z;
    case 12: return x + y; case 13: return -y + z; case 14: return -x + y; default: return -y - z;
  }
}
function perlin(x, y, z) {
  var X = Math.floor(x), Y = Math.floor(y), Z = Math.floor(z);
  x -= X; y -= Y; z -= Z;
  X &= 255; Y &= 255; Z &= 255;
  var u = fade(x), v = fade(y), w = fade(z);
  var A = perm[X] + Y, AA = perm[A] + Z, AB = perm[A + 1] + Z, B = perm[X + 1] + Y, BA = perm[B] + Z, BB = perm[B + 1] + Z;
  return lerp(lerp(lerp(grad(perm[AA], x, y, z), grad(perm[BA], x - 1, y, z), u),
                   lerp(grad(perm[AB], x, y - 1, z), grad(perm[BB], x - 1, y - 1, z), u), v),
              lerp(lerp(grad(perm[AA + 1], x, y, z - 1), grad(perm[BA + 1], x - 1, y, z - 1), u),
                   lerp(grad(perm[AB + 1], x, y - 1, z - 1), grad(perm[BB + 1], x - 1, y - 1, z - 1), u), v), w);
}
put('noise', function (x, y, z) {
  x = num(x, 'noise x'); y = y || 0; z = z || 0;
  var sum = 0, amp = 1, total = 0, f = 1;
  for (var o = 0; o < octaves; o++) {
    sum += amp * perlin(x * f, y * f, z * f);
    total += amp; amp *= falloff; f *= 2;
  }
  return constrain(0.5 + 0.5 * sum / total, 0, 1);
});
put('noiseSeed', noiseSeed);
put('noiseDetail', function (lod, fall) {
  octaves = Math.max(1, Math.min(16, Math.floor(num(lod, 'octaves'))));
  if (fall !== undefined) falloff = constrain(num(fall, 'falloff'), 0.01, 0.99);
});

// ---- vectors (p5.Vector's methods)
function Vec(x, y, z) { this.x = x || 0; this.y = y || 0; this.z = z || 0; }
function args3(a) {
  var x = a[0];
  if (x instanceof Vec) return [x.x, x.y, x.z];
  if (Array.isArray(x)) return [x[0] || 0, x[1] || 0, x[2] || 0];
  if (a.length === 1) return [x, x, x];
  return [x || 0, a[1] || 0, a[2] || 0];
}
Vec.prototype = {
  constructor: Vec,
  set: function () { var v = args3(arguments.length ? arguments : [0, 0, 0]); if (arguments.length === 1 && typeof arguments[0] === 'number') v = [arguments[0], 0, 0]; this.x = v[0]; this.y = v[1]; this.z = v[2]; return this; },
  copy: function () { return new Vec(this.x, this.y, this.z); },
  add: function () { var v = arguments.length === 1 && typeof arguments[0] === 'number' ? [arguments[0], 0, 0] : args3(arguments); this.x += v[0]; this.y += v[1]; this.z += v[2]; return this; },
  sub: function () { var v = arguments.length === 1 && typeof arguments[0] === 'number' ? [arguments[0], 0, 0] : args3(arguments); this.x -= v[0]; this.y -= v[1]; this.z -= v[2]; return this; },
  mult: function () { var v = args3(arguments); this.x *= v[0]; this.y *= v[1]; this.z *= v[2]; return this; },
  div: function () { var v = args3(arguments); if (!v[0] || !v[1] || !v[2]) { if (arguments.length === 1 && typeof arguments[0] === 'number' && !arguments[0]) throw new Error('p5.Vector.div: dividing by 0'); } this.x /= v[0] || 1; this.y /= v[1] || 1; this.z /= v[2] || 1; return this; },
  mag: function () { return Math.hypot(this.x, this.y, this.z); },
  magSq: function () { return this.x * this.x + this.y * this.y + this.z * this.z; },
  dot: function () { var v = args3(arguments); return this.x * v[0] + this.y * v[1] + this.z * v[2]; },
  cross: function (v) { return new Vec(this.y * v.z - this.z * v.y, this.z * v.x - this.x * v.z, this.x * v.y - this.y * v.x); },
  dist: function (v) { return Math.hypot(v.x - this.x, v.y - this.y, v.z - this.z); },
  normalize: function () { var m = this.mag(); if (m > 0) { this.x /= m; this.y /= m; this.z /= m; } return this; },
  limit: function (n) { var m = this.mag(); if (m > n) { this.x *= n / m; this.y *= n / m; this.z *= n / m; } return this; },
  setMag: function (n) { return this.normalize().mult(n); },
  heading: function () { return unang(Math.atan2(this.y, this.x)); },
  setHeading: function (a) { var m = this.mag(); a = ang(a); this.x = m * Math.cos(a); this.y = m * Math.sin(a); return this; },
  rotate: function (a) { a = ang(a); var c = Math.cos(a), s = Math.sin(a), x = this.x * c - this.y * s; this.y = this.x * s + this.y * c; this.x = x; return this; },
  angleBetween: function (v) {
    var d = this.mag() * Math.hypot(v.x, v.y, v.z);
    if (!d) return 0;
    var a = Math.acos(constrain(this.dot(v) / d, -1, 1));
    if (this.x * v.y - this.y * v.x < 0) a = -a;
    return unang(a);
  },
  lerp: function (x, y, z, t) {
    if (x instanceof Vec) { t = y; z = x.z; y = x.y; x = x.x; }
    this.x += (x - this.x) * t; this.y += (y - this.y) * t; this.z += ((z || 0) - this.z) * t; return this;
  },
  equals: function () { var v = args3(arguments); return this.x === v[0] && this.y === v[1] && this.z === v[2]; },
  array: function () { return [this.x, this.y, this.z]; },
  toString: function () { return 'p5.Vector Object : [' + this.x + ', ' + this.y + ', ' + this.z + ']'; }
};
Vec.fromAngle = function (a, len) { a = ang(a); len = len === undefined ? 1 : len; return new Vec(len * Math.cos(a), len * Math.sin(a), 0); };
Vec.fromAngles = function (theta, phi, len) {
  theta = ang(theta); phi = ang(phi); len = len === undefined ? 1 : len;
  return new Vec(len * Math.sin(theta) * Math.sin(phi), -len * Math.cos(theta), len * Math.sin(theta) * Math.cos(phi));
};
Vec.random2D = function () { return Vec.fromAngle(unang(rnd() * TWO_PI)); };
Vec.random3D = function () { var a = rnd() * TWO_PI, z = rnd() * 2 - 1, r = Math.sqrt(1 - z * z); return new Vec(r * Math.cos(a), r * Math.sin(a), z); };
['add', 'sub', 'mult', 'div'].forEach(function (k) { Vec[k] = function (v, w) { return new Vec(v.x, v.y, v.z)[k](w); }; });
Vec.dist = function (a, b) { return a.dist(b); };
Vec.dot = function (a, b) { return a.dot(b); };
Vec.cross = function (a, b) { return a.cross(b); };
Vec.lerp = function (a, b, t) { return a.copy().lerp(b, t); };
Vec.mag = function (v) { return v.mag(); };
Vec.normalize = function (v) { return v.copy().normalize(); };
Vec.angleBetween = function (a, b) { return a.angleBetween(b); };
Vec.copy = function (v) { return v.copy(); };
put('createVector', function (x, y, z) { return new Vec(x, y, z); });
put('p5', { Vector: Vec });
put('p5Vector', Vec);

// ---- colours
var NAMED = {
  black: [0, 0, 0], white: [255, 255, 255], red: [255, 0, 0], green: [0, 128, 0], lime: [0, 255, 0], blue: [0, 0, 255],
  yellow: [255, 255, 0], cyan: [0, 255, 255], aqua: [0, 255, 255], magenta: [255, 0, 255], fuchsia: [255, 0, 255],
  gray: [128, 128, 128], grey: [128, 128, 128], silver: [192, 192, 192], maroon: [128, 0, 0], olive: [128, 128, 0],
  purple: [128, 0, 128], teal: [0, 128, 128], navy: [0, 0, 128], orange: [255, 165, 0], pink: [255, 192, 203],
  brown: [165, 42, 42], gold: [255, 215, 0], coral: [255, 127, 80], salmon: [250, 128, 114], tomato: [255, 99, 71],
  crimson: [220, 20, 60], indigo: [75, 0, 130], violet: [238, 130, 238], orchid: [218, 112, 214], plum: [221, 160, 221],
  khaki: [240, 230, 140], beige: [245, 245, 220], ivory: [255, 255, 240], tan: [210, 180, 140], chocolate: [210, 105, 30],
  sienna: [160, 82, 45], peru: [205, 133, 63], turquoise: [64, 224, 208], skyblue: [135, 206, 235], steelblue: [70, 130, 180],
  royalblue: [65, 105, 225], slategray: [112, 128, 144], darkgray: [169, 169, 169], lightgray: [211, 211, 211],
  darkgreen: [0, 100, 0], forestgreen: [34, 139, 34], seagreen: [46, 139, 87], olivedrab: [107, 142, 35],
  darkred: [139, 0, 0], darkblue: [0, 0, 139], darkorange: [255, 140, 0], hotpink: [255, 105, 180], lavender: [230, 230, 250],
  mintcream: [245, 255, 250], wheat: [245, 222, 179], linen: [250, 240, 230], snow: [255, 250, 250], charcoal: [54, 69, 79]
};
function Color(r, g, b, a) { this.r = r; this.g = g; this.b = b; this.a = a === undefined ? 255 : a; this.levels = [r, g, b, this.a]; }
Color.prototype.toString = function () { return 'rgba(' + Math.round(this.r) + ',' + Math.round(this.g) + ',' + Math.round(this.b) + ',' + (this.a / 255) + ')'; };
Color.prototype.setAlpha = function (a) { this.a = a / S.cmax[3] * 255; this.levels[3] = this.a; };
function hsbToRgb(h, s, v) {
  h = ((h % 1) + 1) % 1 * 6;
  var i = Math.floor(h), f = h - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
  return [[v, t, p], [q, v, p], [p, v, t], [p, q, v], [t, p, v], [v, p, q]][i % 6];
}
function hslToRgb(h, s, l) {
  var v = l + s * Math.min(l, 1 - l);
  return hsbToRgb(h, v ? 2 * (1 - l / v) : 0, v);
}
function colorOf(a) {
  var x = a[0];
  if (x instanceof Color) return x;
  if (Array.isArray(x)) return colorOf(x);
  if (typeof x === 'string') {
    var s = x.trim().toLowerCase(), m;
    if (NAMED[s]) return new Color(NAMED[s][0], NAMED[s][1], NAMED[s][2]);
    if ((m = /^#([0-9a-f]{3,8})$/.exec(s))) {
      var h = m[1];
      if (h.length === 3 || h.length === 4) h = h.split('').map(function (c) { return c + c; }).join('');
      if (h.length !== 6 && h.length !== 8) throw new Error('colour ' + x + ': #rgb, #rrggbb or #rrggbbaa');
      return new Color(parseInt(h.substr(0, 2), 16), parseInt(h.substr(2, 2), 16), parseInt(h.substr(4, 2), 16), h.length === 8 ? parseInt(h.substr(6, 2), 16) : 255);
    }
    if ((m = /^rgba?\(([^)]*)\)$/.exec(s))) {
      var p = m[1].split(',').map(function (t) { return parseFloat(t); });
      return new Color(p[0], p[1], p[2], p.length > 3 ? p[3] * 255 : 255);
    }
    throw new Error('colour ' + JSON.stringify(x) + ': a name (red, steelblue ...), #hex, rgb(r, g, b) or numbers');
  }
  var n = Array.prototype.slice.call(a).map(function (v) { return num(v, 'a colour value'); });
  var M = S.cmax;
  if (n.length <= 2) {  // grey (and alpha)
    var g = S.cmode === K.RGB ? n[0] / M[0] * 255 : n[0] / M[2] * 255;
    return new Color(g, g, g, n.length === 2 ? n[1] / M[3] * 255 : 255);
  }
  var al = n.length > 3 ? n[3] / M[3] * 255 : 255;
  if (S.cmode === K.RGB) return new Color(n[0] / M[0] * 255, n[1] / M[1] * 255, n[2] / M[2] * 255, al);
  var c = (S.cmode === K.HSB ? hsbToRgb : hslToRgb)(n[0] / M[0], n[1] / M[1], n[2] / M[2]);
  return new Color(c[0] * 255, c[1] * 255, c[2] * 255, al);
}
put('color', function () { return colorOf(arguments); });
put('colorMode', function (mode, a, b, c, d) {
  S.cmode = mode === K.HSB ? K.HSB : mode === K.HSL ? K.HSL : K.RGB;
  S.cmax = S.cmode === K.RGB ? [255, 255, 255, 255] : [360, 100, 100, 1];
  if (a !== undefined && b === undefined) S.cmax = [a, a, a, a];
  else if (c !== undefined) S.cmax = [a, b, c, d === undefined ? S.cmax[3] : d];
});
put('lerpColor', function (c1, c2, t) {
  c1 = colorOf([c1]); c2 = colorOf([c2]); t = constrain(t, 0, 1);
  return new Color(lerp(c1.r, c2.r, t), lerp(c1.g, c2.g, t), lerp(c1.b, c2.b, t), lerp(c1.a, c2.a, t));
});
put('red', function (c) { return colorOf([c]).r; });
put('green', function (c) { return colorOf([c]).g; });
put('blue', function (c) { return colorOf([c]).b; });
put('alpha', function (c) { return colorOf([c]).a; });
put('stroke', function () { S.stroke = colorOf(arguments); S.strokeOn = true; });
put('noStroke', function () { S.strokeOn = false; });
put('fill', function () { S.fill = colorOf(arguments); S.fillOn = true; });
put('noFill', function () { S.fillOn = false; });
put('strokeWeight', function (w) { S.weight = num(w, 'strokeWeight'); });
put('layer', function (name) { S.layer = name === undefined || name === null ? '' : String(name); });
put('rectMode', function (m) { S.rectMode = m; });
put('ellipseMode', function (m) { S.ellipseMode = m; });

// ---- transforms
put('translate', function (x, y, z) {
  if (x instanceof Vec) { z = x.z; y = x.y; x = x.x; }
  S.m = mul(S.m, [1, 0, 0, num(x, 'x'), 0, 1, 0, num(y || 0, 'y'), 0, 0, 1, num(z || 0, 'z'), 0, 0, 0, 1]);
});
function rotZ(a) { var c = Math.cos(a), s = Math.sin(a); return [c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; }
put('rotate', function (a, axis) {
  a = ang(num(a, 'angle'));
  if (axis === undefined) { S.m = mul(S.m, rotZ(a)); return; }
  var v = axis instanceof Vec ? [axis.x, axis.y, axis.z] : axis, l = Math.hypot(v[0], v[1], v[2]);
  var x = v[0] / l, y = v[1] / l, z = v[2] / l, c = Math.cos(a), s = Math.sin(a), t = 1 - c;
  S.m = mul(S.m, [t * x * x + c, t * x * y - s * z, t * x * z + s * y, 0, t * x * y + s * z, t * y * y + c, t * y * z - s * x, 0,
                  t * x * z - s * y, t * y * z + s * x, t * z * z + c, 0, 0, 0, 0, 1]);
});
put('rotateZ', function (a) { S.m = mul(S.m, rotZ(ang(num(a, 'angle')))); });
put('rotateX', function (a) { a = ang(num(a, 'angle')); var c = Math.cos(a), s = Math.sin(a); S.m = mul(S.m, [1, 0, 0, 0, 0, c, -s, 0, 0, s, c, 0, 0, 0, 0, 1]); });
put('rotateY', function (a) { a = ang(num(a, 'angle')); var c = Math.cos(a), s = Math.sin(a); S.m = mul(S.m, [c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0, 0, 0, 0, 1]); });
put('scale', function (x, y, z) {
  if (x instanceof Vec) { z = x.z; y = x.y; x = x.x; }
  else if (Array.isArray(x)) { z = x[2]; y = x[1]; x = x[0]; }
  num(x, 'scale');
  if (y === undefined) { y = x; z = z === undefined ? x : z; }
  if (z === undefined) z = 1;
  if (!x || !y || !z) throw new Error('scale by 0 flattens the drawing');
  S.m = mul(S.m, [x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1]);
});
put('shearX', function (a) { S.m = mul(S.m, [1, Math.tan(ang(a)), 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]); });
put('shearY', function (a) { S.m = mul(S.m, [1, 0, 0, 0, Math.tan(ang(a)), 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]); });
put('applyMatrix', function () {
  var a = Array.isArray(arguments[0]) ? arguments[0] : Array.prototype.slice.call(arguments);
  if (a.length === 6) S.m = mul(S.m, [a[0], a[2], 0, a[4], a[1], a[3], 0, a[5], 0, 0, 1, 0, 0, 0, 0, 1]);
  else if (a.length === 16) S.m = mul(S.m, [a[0], a[4], a[8], a[12], a[1], a[5], a[9], a[13], a[2], a[6], a[10], a[14], a[3], a[7], a[11], a[15]]);
  else throw new Error('applyMatrix(a, b, c, d, e, f) or 16 numbers');
});
put('resetMatrix', function () { S.m = S.base.slice(); });
put('push', function () {
  S.stack.push({ m: S.m.slice(), stroke: S.stroke, strokeOn: S.strokeOn, fill: S.fill, fillOn: S.fillOn, weight: S.weight, layer: S.layer,
                 rectMode: S.rectMode, ellipseMode: S.ellipseMode, cmode: S.cmode, cmax: S.cmax.slice() });
});
put('pop', function () {
  var s = S.stack.pop();
  if (!s) throw new Error('pop() without a push() before it');
  for (var k in s) S[k] = s[k];
});
// The current transform as 16 numbers (rows), for checking.
put('getMatrix', function () { return S.m.slice(); });

// ---- shapes: each one waits, and is made with the others in a batch; its id is there when read
function Shape(kind) { this.kind = kind; }
Object.defineProperty(Shape.prototype, 'id', { get: function () { ready(this); return this._ids[0]; } });
Object.defineProperty(Shape.prototype, 'ids', { get: function () { ready(this); return this._ids.slice(); } });
function ready(h) { if (!h._ids) flush(); if (!h._ids) throw new Error(h.kind + ': it was not made'); }
function settle(h, ids) {
  Object.defineProperty(h, '_ids', { value: ids, writable: true, configurable: true });
  Object.defineProperty(h, 'id', { value: ids[0], enumerable: true, writable: true, configurable: true });
  Object.defineProperty(h, 'ids', { value: ids, enumerable: true, writable: true, configurable: true });
}
function flush() {
  if (!pending.length) return;
  var batch = pending;
  pending = [];
  var r = H.creative('make', batch.map(function (h) { return h._spec; }));
  var out = r.out || [];
  for (var i = 0; i < batch.length; i++) { settle(batch[i], out[i] || []); batch[i]._spec = null; }
}
function emit(spec, src, fillable) {
  spec.src = src;
  var col = S.strokeOn && S.stroke ? S.stroke : (S.fillOn && S.fill && fillable ? S.fill : null);
  if (col) spec.col = [col.r, col.g, col.b];
  if (fillable && S.fillOn) {
    spec.fill = true;
    if (S.fill) spec.fcol = [S.fill.r, S.fill.g, S.fill.b];
    if (!S.strokeOn) spec.line = false;
  }
  if (S.weight > 0) spec.w = S.weight;
  if (S.layer) spec.lay = S.layer;
  var h = new Shape(src);
  Object.defineProperty(h, '_spec', { value: spec, writable: true, configurable: true });
  pending.push(h);
  all.push(h);
  if (pending.length >= 2000) flush();
  return h;
}
function flat(points) { var a = []; for (var i = 0; i < points.length; i++) a.push(points[i][0], points[i][1], points[i][2]); return a; }
function nums(a, what) { for (var i = 0; i < a.length; i++) num(a[i], what); return a; }

put('point', function (x, y, z) {
  if (x instanceof Vec) { z = x.z; y = x.y; x = x.x; }
  nums([x, y, z || 0], 'point');
  return emit({ t: 'pt', p: T(x, y, z) }, 'point', false);
});
put('line', function () {
  var a = nums(Array.prototype.slice.call(arguments), 'line');
  var p, q;
  if (a.length === 4) { p = T(a[0], a[1], 0); q = T(a[2], a[3], 0); }
  else if (a.length === 6) { p = T(a[0], a[1], a[2]); q = T(a[3], a[4], a[5]); }
  else throw new Error('line(x1, y1, x2, y2) or line(x1, y1, z1, x2, y2, z2)');
  return emit({ t: 'ln', a: p, b: q }, 'line', false);
});
function conicSpec(cx, cy, rx, ry, a0, a1, mode) {
  return { t: 'conic', o: T(cx, cy, 0), x: TV(rx, 0, 0), y: TV(0, ry, 0), a0: a0, a1: a1, m: mode || 0 };
}
function ellipseBox(x, y, w, h) {
  // Its centre and half sizes, by ellipseMode.
  if (h === undefined) h = w;
  var m = S.ellipseMode;
  if (m === K.RADIUS) return [x, y, Math.abs(w), Math.abs(h)];
  if (m === K.CORNER) return [x + w / 2, y + h / 2, Math.abs(w) / 2, Math.abs(h) / 2];
  if (m === K.CORNERS) return [(x + w) / 2, (y + h) / 2, Math.abs(w - x) / 2, Math.abs(h - y) / 2];
  return [x, y, Math.abs(w) / 2, Math.abs(h) / 2];
}
function ellipse(x, y, w, h, src) {
  nums([x, y, w, h === undefined ? w : h], src || 'ellipse');
  var e = ellipseBox(x, y, w, h);
  if (!(e[2] > 0) || !(e[3] > 0)) throw new Error((src || 'ellipse') + ': its size is 0');
  return emit(conicSpec(e[0], e[1], e[2], e[3], 0, TWO_PI, 0), src || 'ellipse', true);
}
put('ellipse', function (x, y, w, h) { return ellipse(x, y, w, h, 'ellipse'); });
put('circle', function (x, y, d) { return ellipse(x, y, d, d, 'circle'); });
put('arc', function (x, y, w, h, start, stop, mode) {
  nums([x, y, w, h, start, stop], 'arc');
  var e = ellipseBox(x, y, w, h);
  var a0 = ang(start), a1 = ang(stop);
  while (a1 <= a0) a1 += TWO_PI;
  if (a1 - a0 > TWO_PI) a1 = a0 + TWO_PI;
  var m = mode === K.CHORD ? 1 : mode === K.PIE ? 2 : 0;
  return emit(conicSpec(e[0], e[1], e[2], e[3], a0, a1, m), 'arc', true);
});
function rectBox(x, y, w, h) {
  if (h === undefined) h = w;
  var m = S.rectMode;
  if (m === K.CENTER) { x -= w / 2; y -= h / 2; }
  else if (m === K.RADIUS) { x -= w; y -= h; w *= 2; h *= 2; }
  else if (m === K.CORNERS) { w = w - x; h = h - y; }
  if (w < 0) { x += w; w = -w; }
  if (h < 0) { y += h; h = -h; }
  return [x, y, w, h];
}
function rect(x, y, w, h, r0, r1, r2, r3, src) {
  nums([x, y, w, h === undefined ? w : h], src);
  var b = rectBox(x, y, w, h);
  x = b[0]; y = b[1]; w = b[2]; h = b[3];
  if (!(w > 0) || !(h > 0)) throw new Error(src + ': its size is 0');
  if (r0 === undefined) return emit({ t: 'pl', p: flat([T(x, y), T(x + w, y), T(x + w, y + h), T(x, y + h)]), c: true }, src, true);
  if (r1 === undefined) r1 = r2 = r3 = r0;
  var lim = Math.min(w, h) / 2, r = [r0, r1, r2, r3].map(function (v) { return constrain(num(v, 'corner radius'), 0, lim); });
  var segs = [], corners = [[x + w - r[1], y + r[1], -PI / 2], [x + w - r[2], y + h - r[2], 0], [x + r[3], y + h - r[3], PI / 2], [x + r[0], y + r[0], PI]];
  var ri = [r[1], r[2], r[3], r[0]], last = T(x + r[0], y);
  for (var i = 0; i < 4; i++) {
    var c = corners[i], rr = ri[i];
    var s = [c[0] + rr * Math.cos(c[2]), c[1] + rr * Math.sin(c[2])];
    var e = [c[0] + rr * Math.cos(c[2] + PI / 2), c[1] + rr * Math.sin(c[2] + PI / 2)];
    var sp = T(s[0], s[1]);
    segs.push(['l'].concat(last, sp));
    if (rr > 0) { var o = T(c[0], c[1]); segs.push(['a'].concat(o, TV(rr, 0, 0), TV(0, rr, 0), [c[2], c[2] + PI / 2])); }
    last = T(e[0], e[1]);
  }
  return emit({ t: 'path', s: segs, c: true }, src, true);
}
put('rect', function (x, y, w, h, a, b, c, d) { return rect(x, y, w, h, a, b, c, d, 'rect'); });
put('square', function (x, y, s, a, b, c, d) { return rect(x, y, s, s, a, b, c, d, 'square'); });
function poly(a, n, src) {
  nums(a, src);
  var pts = [];
  if (a.length === n * 2) for (var i = 0; i < n; i++) pts.push(T(a[2 * i], a[2 * i + 1], 0));
  else if (a.length === n * 3) for (var j = 0; j < n; j++) pts.push(T(a[3 * j], a[3 * j + 1], a[3 * j + 2]));
  else throw new Error(src + ': ' + (n * 2) + ' numbers (x, y each) or ' + (n * 3) + ' (x, y, z each)');
  return pts;
}
put('triangle', function () { return emit({ t: 'pl', p: flat(poly(Array.prototype.slice.call(arguments), 3, 'triangle')), c: true }, 'triangle', true); });
put('quad', function () { return emit({ t: 'pl', p: flat(poly(Array.prototype.slice.call(arguments), 4, 'quad')), c: true }, 'quad', true); });
put('bezier', function () { return emit({ t: 'pb', p: flat(poly(Array.prototype.slice.call(arguments), 4, 'bezier')) }, 'bezier', true); });
// Catmull-Rom through points: each piece between p[i] and p[i+1] is the bezier with handles (p[i+1] - p[i-1]) / 6 and
// (p[i+2] - p[i]) / 6 (exact: the two curves are the same cubic).
function crBezier(p, closed) {
  var n = p.length, cv = [], k = closed ? n : n - 3;
  function at(i) { return closed ? p[((i % n) + n) % n] : p[i]; }
  for (var s = 0; s < k; s++) {
    var i = closed ? s : s + 1, a = at(i - 1), b = at(i), c = at(i + 1), d = at(i + 2);
    if (s === 0) cv.push(b);
    cv.push([b[0] + (c[0] - a[0]) / 6, b[1] + (c[1] - a[1]) / 6, b[2] + (c[2] - a[2]) / 6],
            [c[0] - (d[0] - b[0]) / 6, c[1] - (d[1] - b[1]) / 6, c[2] - (d[2] - b[2]) / 6], c);
  }
  return cv;
}
put('curve', function () {
  var p = poly(Array.prototype.slice.call(arguments), 4, 'curve');
  return emit({ t: 'pb', p: flat(crBezier(p, false)) }, 'curve', true);
});

// beginShape / vertex / curveVertex / bezierVertex / quadraticVertex / endShape
put('beginShape', function (kind) { S.shape = { kind: kind || null, v: [] }; });
function inShape(what) { if (!S.shape) throw new Error(what + ' outside beginShape() ... endShape()'); return S.shape; }
put('vertex', function (x, y, z) {
  if (x instanceof Vec) { z = x.z; y = x.y; x = x.x; }
  nums([x, y, z || 0], 'vertex');
  inShape('vertex').v.push({ k: 'v', p: T(x, y, z || 0) });
});
put('curveVertex', function (x, y, z) { nums([x, y, z || 0], 'curveVertex'); inShape('curveVertex').v.push({ k: 'c', p: T(x, y, z || 0) }); });
put('bezierVertex', function () {
  var a = nums(Array.prototype.slice.call(arguments), 'bezierVertex'), sh = inShape('bezierVertex');
  if (a.length === 6) sh.v.push({ k: 'b', c1: T(a[0], a[1]), c2: T(a[2], a[3]), p: T(a[4], a[5]) });
  else if (a.length === 9) sh.v.push({ k: 'b', c1: T(a[0], a[1], a[2]), c2: T(a[3], a[4], a[5]), p: T(a[6], a[7], a[8]) });
  else throw new Error('bezierVertex(cx1, cy1, cx2, cy2, x, y) (or with z: 9 numbers)');
});
put('quadraticVertex', function () {
  var a = nums(Array.prototype.slice.call(arguments), 'quadraticVertex'), sh = inShape('quadraticVertex');
  if (a.length === 4) sh.v.push({ k: 'q', c: T(a[0], a[1]), p: T(a[2], a[3]) });
  else if (a.length === 6) sh.v.push({ k: 'q', c: T(a[0], a[1], a[2]), p: T(a[3], a[4], a[5]) });
  else throw new Error('quadraticVertex(cx, cy, x, y) (or with z: 6 numbers)');
});
put('beginContour', function () { throw new Error('beginContour: holes are not drawn (draw the hole as its own shape; PlanarSrf or dn.difference makes the hole)'); });
put('endContour', function () {});
function same(a, b) { return Math.abs(a[0] - b[0]) + Math.abs(a[1] - b[1]) + Math.abs(a[2] - b[2]) < 1e-12; }
put('endShape', function (mode) {
  var sh = inShape('endShape'), v = sh.v, close = mode === K.CLOSE, i;
  S.shape = null;
  var pts = v.map(function (e) { return e.p; });
  function many(groups, src) {
    var out = groups.map(function (g) { return emit({ t: 'pl', p: flat(g), c: true }, src, true); });
    return out;
  }
  switch (sh.kind) {
    case K.POINTS: return pts.map(function (p) { return emit({ t: 'pt', p: p }, 'point', false); });
    case K.LINES: { var ls = []; for (i = 0; i + 1 < pts.length; i += 2) ls.push(emit({ t: 'ln', a: pts[i], b: pts[i + 1] }, 'line', false)); return ls; }
    case K.TRIANGLES: { var t = []; for (i = 0; i + 2 < pts.length; i += 3) t.push(pts.slice(i, i + 3)); return many(t, 'triangle'); }
    case K.TRIANGLE_STRIP: { var ts = []; for (i = 0; i + 2 < pts.length; i++) ts.push([pts[i], pts[i + 1], pts[i + 2]]); return many(ts, 'triangle'); }
    case K.TRIANGLE_FAN: { var tf = []; for (i = 1; i + 1 < pts.length; i++) tf.push([pts[0], pts[i], pts[i + 1]]); return many(tf, 'triangle'); }
    case K.QUADS: { var q = []; for (i = 0; i + 3 < pts.length; i += 4) q.push(pts.slice(i, i + 4)); return many(q, 'quad'); }
    case K.QUAD_STRIP: { var qs = []; for (i = 0; i + 3 < pts.length; i += 2) qs.push([pts[i], pts[i + 1], pts[i + 3], pts[i + 2]]); return many(qs, 'quad'); }
  }
  if (!v.length) throw new Error('endShape: the shape has no vertices');
  var kinds = {};
  v.forEach(function (e) { kinds[e.k] = true; });
  if (kinds.c) {
    if (kinds.v || kinds.b || kinds.q) throw new Error('endShape: curveVertex cannot be mixed with vertex or bezierVertex in one shape (draw them as separate shapes)');
    if (close) {
      if (pts.length < 3) throw new Error('endShape(CLOSE): a closed curve needs 3 curveVertex points or more');
      return emit({ t: 'pb', p: flat(crBezier(pts, true)), c: true }, 'curveVertex', true);
    }
    if (pts.length < 4) throw new Error('endShape: curveVertex needs 4 points or more (the first and last only steer the ends)');
    return emit({ t: 'pb', p: flat(crBezier(pts, false)) }, 'curveVertex', true);
  }
  if (!kinds.b && !kinds.q) {
    if (pts.length === 1) return emit({ t: 'pt', p: pts[0] }, 'point', false);
    if (pts.length === 2 || (pts.length === 3 && close && same(pts[0], pts[2])))
      return emit({ t: 'ln', a: pts[0], b: pts[1] }, 'line', false);
    return emit({ t: 'pl', p: flat(pts), c: close }, 'shape', true);
  }
  if (v[0].k !== 'v') throw new Error('endShape: a shape with bezierVertex starts with vertex(x, y)');
  var segs = [], cv = [v[0].p], onlyCurves = true, at = v[0].p;
  for (i = 1; i < v.length; i++) {
    var e = v[i];
    if (e.k === 'v') { segs.push(['l'].concat(at, e.p)); onlyCurves = false; at = e.p; continue; }
    var c1 = e.c1, c2 = e.c2;
    if (e.k === 'q') {  // the same curve as a cubic
      c1 = [at[0] + 2 / 3 * (e.c[0] - at[0]), at[1] + 2 / 3 * (e.c[1] - at[1]), at[2] + 2 / 3 * (e.c[2] - at[2])];
      c2 = [e.p[0] + 2 / 3 * (e.c[0] - e.p[0]), e.p[1] + 2 / 3 * (e.c[1] - e.p[1]), e.p[2] + 2 / 3 * (e.c[2] - e.p[2])];
    }
    segs.push(['b'].concat(at, c1, c2, e.p));
    cv.push(c1, c2, e.p);
    at = e.p;
  }
  if (onlyCurves && (!close || same(cv[0], cv[cv.length - 1]))) return emit({ t: 'pb', p: flat(cv), c: close }, 'shape', true);
  return emit({ t: 'path', s: segs, c: close }, 'shape', true);
});

// ---- from 2D to 3D
function isOpts(o) { return o && typeof o === 'object' && !Array.isArray(o) && !(o instanceof Shape) && typeof o.id !== 'number' && !Array.isArray(o.ids); }
// The shapes a step works on: those given (shapes, their lists, ids, dn results), or else everything drawn since the
// last such step.
function targets(shapes) {
  if (shapes === undefined || shapes === null) { var l = all.slice(since); since = all.length; return l; }
  var out = [];
  (function add(x) {
    if (x === undefined || x === null) return;
    if (Array.isArray(x)) x.forEach(add);
    else if (x instanceof Shape) out.push(x);
    else if (typeof x === 'number') out.push({ _raw: x });
    else if (typeof x === 'object' && Array.isArray(x.ids)) x.ids.forEach(add);
    else if (typeof x === 'object' && typeof x.id === 'number') out.push({ _raw: x.id });
    else throw new Error('shapes: what drawing returned, ids or dn results; got ' + JSON.stringify(x));
  })(shapes);
  since = all.length;
  return out;
}
function waiting(h) { return h instanceof Shape && h._spec && !h._ids; }
function madeLater(list, op, data) {
  // Shapes already made: done on their objects, the handles then name the new ones.
  var ids = [], owners = [];
  list.forEach(function (h) {
    if (waiting(h)) return;
    var hid = h._raw !== undefined ? [h._raw] : h.ids.filter(function (id) { return typeof id === 'number'; });
    hid.forEach(function (id) { ids.push(id); owners.push(h); });
  });
  if (!ids.length) return [];
  data.ids = ids;
  var r = H.creative(op, data), made = [], per = new Map();
  (r.out || []).forEach(function (got, i) {
    var h = owners[i];
    if (h instanceof Shape) per.set(h, (per.get(h) || []).concat(got));
    got.forEach(function (id) { made.push(id); });
  });
  per.forEach(function (got, h) { settle(h, data.keep ? h._ids.concat(got) : got); });
  return made;
}
put('extrude', function (h, shapes, o) {
  if (o === undefined && isOpts(shapes)) { o = shapes; shapes = undefined; }
  o = o || {};
  var v = h instanceof Vec ? [h.x, h.y, h.z] : Array.isArray(h) ? [num(h[0]), num(h[1]), num(h[2] || 0)] : TV(0, 0, num(h, 'extrude height'));
  if (!(Math.hypot(v[0], v[1], v[2]) > 0)) throw new Error('extrude: a height that is not 0');
  var list = targets(shapes);
  list.forEach(function (s) { if (waiting(s)) { s._spec.ex = v; if (!o.keep) s._spec.line = false; s._spec.src += ' + extrude'; } });
  madeLater(list, 'extrude', { v: v, keep: !!o.keep });
  return list.filter(function (s) { return s instanceof Shape; });
});
put('pipe', function (r, shapes, o) {
  if (isOpts(r) && shapes === undefined) { o = r; r = undefined; }
  else if (o === undefined && isOpts(shapes)) { o = shapes; shapes = undefined; }
  if (r !== undefined && typeof r !== 'number') { shapes = r; r = undefined; }
  o = o || {};
  var list = targets(shapes);
  list.forEach(function (s) {
    if (!waiting(s)) return;
    var rr = r !== undefined ? r : (s._spec.w || 0) / 2;
    if (!(rr > 0)) throw new Error('pipe: give the radius (pipe(r)), or set strokeWeight before drawing (its half is the radius)');
    s._spec.pipe = rr; s._spec.cap = o.cap || 'flat';
    if (!o.keep) s._spec.line = false;
    s._spec.src += ' + pipe';
  });
  if (r === undefined && list.some(function (s) { return !waiting(s); })) throw new Error('pipe: shapes already made need the radius: pipe(r, shapes)');
  madeLater(list, 'pipe', { r: r || 0, cap: o.cap || 'flat', keep: !!o.keep });
  return list.filter(function (s) { return s instanceof Shape; });
});
function liftFlat(a, fn) { for (var i = 0; i + 2 < a.length; i += 3) a[i + 2] += num(fn(a[i], a[i + 1], a[i + 2]), 'lift'); }
put('lift', function (fn, shapes) {
  if (typeof fn !== 'function') { var dz = num(fn, 'lift'); fn = function () { return dz; }; }
  var list = targets(shapes);
  list.forEach(function (s) {
    if (!waiting(s)) throw new Error('lift: ' + (s.kind || 'object') + ' is already made (lift shapes before their ids are read)');
    var p = s._spec;
    if (p.t === 'pt' || p.t === 'conic') liftFlat(p.t === 'pt' ? p.p : p.o, fn);
    else if (p.t === 'ln') { liftFlat(p.a, fn); liftFlat(p.b, fn); }
    else if (p.t === 'pl' || p.t === 'pb' || p.t === 'srf') liftFlat(p.p, fn);
    else if (p.t === 'mesh') liftFlat(p.v, fn);
    else if (p.t === 'path') p.s.forEach(function (g) { var n = g[0] === 'a' ? 3 : g.length - 1, a = g.slice(1, 1 + n); liftFlat(a, fn); for (var i = 0; i < n; i++) g[1 + i] = a[i]; });
  });
  return list;
});
put('loft', function (shapes, o) {
  flush();
  var list = targets(shapes);
  if (list.length < 2) throw new Error('loft: two curves or more');
  return dn.loft(list.map(function (s) { return s._raw !== undefined ? s._raw : s.id; }), o);
});
put('heightField', function (fn, o) {
  o = o || {};
  var x0 = o.x || 0, y0 = o.y || 0, w = o.w === undefined ? global.width : o.w, h = o.h === undefined ? global.height : o.h;
  var nx = Math.floor(o.nx || 40), ny = Math.floor(o.ny || nx);
  if (nx < 1 || ny < 1 || (nx + 1) * (ny + 1) > 250000) throw new Error('heightField: nx, ny from 1 to about 500');
  var p = [];
  for (var i = 0; i <= nx; i++)
    for (var j = 0; j <= ny; j++) {
      var x = x0 + w * i / nx, y = y0 + h * j / ny, q = T(x, y, num(fn(x, y), 'height'));
      p.push(q[0], q[1], q[2]);
    }
  if (o.surface) return emit({ t: 'srf', nu: nx + 1, nv: ny + 1, p: p }, 'heightField', false);
  var f = [];
  for (var a = 0; a < nx; a++)
    for (var b = 0; b < ny; b++) f.push([a * (ny + 1) + b, (a + 1) * (ny + 1) + b, (a + 1) * (ny + 1) + b + 1, a * (ny + 1) + b + 1]);
  return emit({ t: 'mesh', v: p, f: f }, 'heightField', false);
});
put('drawn', function () { flush(); return all.slice(); });

hide('__dnCreativeFinish', function () {
  if (S.shape) { S.shape = null; throw new Error('beginShape() was not ended with endShape()'); }
  flush();
});
// Card 40A: the JavaScript node's items share one engine: each starts with the drawing state a fresh run has.
hide('__dnCreativeReset', function () {
  S.m = ident(); S.base = ident(); S.stack = [];
  S.stroke = null; S.strokeOn = true; S.fill = null; S.fillOn = false; S.weight = 0; S.layer = '';
  S.rectMode = K.CORNER; S.ellipseMode = K.CENTER; S.deg = false; S.cmode = K.RGB; S.cmax = [255, 255, 255, 255]; S.shape = null;
  pending = []; all = []; since = 0; t0 = Date.now();
  put('width', 100); put('height', 100); put('frameCount', 0);
  octaves = 4; falloff = 0.5;
  randomSeed(Math.floor(Math.random() * 4294967295));
  noiseSeed(Math.floor(Math.random() * 4294967295));
});
})(this);
)DNJS";
}

QString creativeWrap(const QString& code)
{
    static const QString mark = QStringLiteral("/*dnurbs:sketch*/");
    if (code.contains(mark)) return code;
    static const QRegularExpression defines(QStringLiteral("(\\bfunction\\s+(setup|draw)\\s*\\()|(\\b(var|let|const)\\s+(setup|draw)\\s*=)"));
    if (!defines.match(code).hasMatch()) return code;
    static const QRegularExpression callsSetup(QStringLiteral("(?<!function )(?<![\\w.$])setup\\s*\\(\\s*\\)"));
    static const QRegularExpression callsDraw(QStringLiteral("(?<!function )(?<![\\w.$])draw\\s*\\(\\s*\\)"));
    QString tail = QStringLiteral("\n;") + mark;
    if (!callsSetup.match(code).hasMatch()) tail += QStringLiteral(" if (typeof setup === 'function') setup();");
    if (!callsDraw.match(code).hasMatch()) tail += QStringLiteral(" if (typeof draw === 'function') { frameCount = 1; draw(); }");
    return code + tail;
}

}  // namespace dn::code
