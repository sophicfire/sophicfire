// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37F (docs/commands/batch37_plan.md): run_code's library `dn` (its JavaScript) and its documentation. The design
// is DNURBS's own: functions named as DNURBS's commands and intents are (box, sphere, loft, sweep1, union, difference,
// fillet, extrudeSubD, toNurbs ...), points as plain [x, y, z] lists, every function that changes the model answering
// a plain object {id, ids, made, changed, removed} whose ids later calls take.
#include "code/CodeApi.h"

#include <QRegularExpression>
#include <QStringList>

namespace dn::code {

const char* codePrelude()
{
    return R"DNJS(
(function (global) {
'use strict';
const H = global.__dnHost;
delete global.__dnHost;

function show(v) { return typeof v === 'string' ? v : JSON.stringify(v); }
global.print = function () { H.print(Array.prototype.map.call(arguments, show).join(' ')); };
global.console = Object.freeze({ log: global.print, info: global.print, warn: global.print, error: global.print });

// Card 77H (58J): what the host gives back as JavaScript values of its own (Qt's list wrappers fail Array.isArray, so
// dn.circle(dn.surfaceAt(...).point, ...) was refused): copied into plain arrays and objects.
function listLike(v) {
  if (v === null || typeof v !== 'object' || Array.isArray(v) || !Number.isInteger(v.length) || v.length < 0) return false;
  return v.length === 0 ? Object.keys(v).filter(function (k) { return k !== 'length'; }).length === 0 : (v.length - 1) in v;
}
function plain(v) {
  if (v === null || typeof v !== 'object') return v;
  if (Array.isArray(v) || listLike(v)) { var a = []; for (var i = 0; i < v.length; i++) a.push(plain(v[i])); return a; }
  var o = {};
  Object.keys(v).forEach(function (k) { o[k] = plain(v[k]); });
  return o;
}
// ---- points and vectors: plain lists [x, y, z] ([x, y] is z 0; {x, y, z} is taken too)
function P(p, what) {
  if (listLike(p)) p = plain(p);
  if (Array.isArray(p) && (p.length === 2 || p.length === 3) && p.every(function (n) { return typeof n === 'number' && isFinite(n); }))
    return [p[0], p[1], p.length === 3 ? p[2] : 0];
  if (p && typeof p === 'object' && typeof p.x === 'number' && typeof p.y === 'number') return [p.x, p.y, p.z || 0];
  throw new Error((what || 'a point') + ' is [x, y, z]; got ' + JSON.stringify(p));
}
function num(n, what) {
  if (typeof n !== 'number' || !isFinite(n)) throw new Error((what || 'a number') + ' is a number; got ' + JSON.stringify(n));
  return n;
}
function fmt(n) {
  if (Math.abs(n) < 1e-10) return '0';
  var s = String(Math.round(n * 1e9) / 1e9);
  if (s.indexOf('e') >= 0) s = n.toFixed(9).replace(/\.?0+$/, '');
  return s;
}
function pt(p, what) { return P(p, what).map(fmt).join(','); }
// Object ids from: an id, a result of dn ({id, ids}), a row ({id}), or a list of them.
function ids(x, what) {
  var out = [];
  (function add(v) {
    if (v === undefined || v === null) return;
    if (typeof v === 'number') out.push(v);
    else if (Array.isArray(v)) v.forEach(add);
    else if (typeof v === 'object' && Array.isArray(v.ids) && v.ids.length) v.ids.forEach(add);
    else if (typeof v === 'object' && typeof v.id === 'number') out.push(v.id);
    else throw new Error((what || 'objects') + ': an id, a result of dn, or a list of them; got ' + JSON.stringify(v));
  })(x);
  if (!out.length) throw new Error((what || 'objects') + ': none given');
  return out;
}
function one(x, what) {
  var l = ids(x, what);
  if (l.length !== 1) throw new Error((what || 'an object') + ': one object, not ' + l.length);
  return l[0];
}
// A result: {id, ids, made, changed, removed}; id is the first new object (or, none new, the first changed).
function R(r) {
  r = r || {};
  r.made = r.made || []; r.changed = r.changed || []; r.removed = r.removed || [];
  r.ids = r.made.length ? r.made.slice() : r.changed.slice();
  r.id = r.ids.length ? r.ids[0] : undefined;
  return r;
}
function opts(o) { return o || {}; }
function yesNo(b) { return b ? 'Yes' : 'No'; }

var V = {
  // Card 58A (batch46 L04): also one point given whole ([x, y, z], [x, y], {x, y, z}) or as text ('x,y,z', '(x, y, z)').
  point: function (x, y, z) {
    if (y === undefined && z === undefined) {
      if (typeof x === 'string') {
        var t = x.trim().replace(/^[\(\[]\s*/, '').replace(/\s*[\)\]]$/, '').split(/\s*,\s*/).map(Number);
        if ((t.length === 2 || t.length === 3) && t.every(function (n) { return isFinite(n); })) return [t[0], t[1], t.length === 3 ? t[2] : 0];
        throw new Error("dn.point: give x, y, z (or [x, y, z], or 'x,y,z'); got " + JSON.stringify(x));
      }
      if (x !== undefined && typeof x !== 'number') return P(x, 'dn.point');
      throw new Error('dn.point: give x, y, z (or [x, y, z]); got only ' + JSON.stringify(x));
    }
    return [num(x, 'x'), num(y, 'y'), z === undefined ? 0 : num(z, 'z')];
  },
  add: function (a, b) { a = P(a); b = P(b); return [a[0] + b[0], a[1] + b[1], a[2] + b[2]]; },
  sub: function (a, b) { a = P(a); b = P(b); return [a[0] - b[0], a[1] - b[1], a[2] - b[2]]; },
  mul: function (v, s) { v = P(v); return [v[0] * s, v[1] * s, v[2] * s]; },
  dot: function (a, b) { a = P(a); b = P(b); return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; },
  cross: function (a, b) { a = P(a); b = P(b); return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]; },
  length: function (v) { v = P(v); return Math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); },
  unit: function (v) { var l = V.length(v); if (!(l > 0)) throw new Error('unit: a vector of length 0'); return V.mul(v, 1 / l); },
  distance: function (a, b) { return V.length(V.sub(a, b)); },
  lerp: function (a, b, t) { a = P(a); b = P(b); return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t]; },
  polar: function (r, deg, z) { var a = deg * Math.PI / 180; return [r * Math.cos(a), r * Math.sin(a), z || 0]; },
  rad: function (deg) { return deg * Math.PI / 180; },
  deg: function (rad) { return rad * 180 / Math.PI; },
  range: function (a, b, step) {
    if (b === undefined) { b = a; a = 0; }
    step = step || 1;
    var out = [];
    for (var v = a; step > 0 ? v < b - 1e-12 : v > b + 1e-12; v += step) out.push(v);
    return out;
  },
  linspace: function (a, b, n) {
    var out = [];
    for (var i = 0; i < n; i++) out.push(n === 1 ? a : a + (b - a) * i / (n - 1));
    return out;
  },
  plane: function (origin, normal, xaxis) {
    var o = P(origin, 'origin'), z = V.unit(normal ? P(normal, 'normal') : [0, 0, 1]);
    var x = xaxis ? P(xaxis, 'xaxis') : (Math.abs(z[2]) > 0.999 ? [1, 0, 0] : V.cross([0, 0, 1], z));
    x = V.unit(V.sub(x, V.mul(z, V.dot(x, z))));
    return { origin: o, x: x, y: V.cross(z, x), z: z };
  }
};
V.vector = V.point;

// ---- transforms as 4 x 4 matrices (rows)
var M = {
  identity: function () { return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; },
  translation: function (v) { v = P(v, 'the move'); return [1, 0, 0, v[0], 0, 1, 0, v[1], 0, 0, 1, v[2], 0, 0, 0, 1]; },
  rotation: function (deg, axis, center) {
    var a = V.unit(axis ? P(axis, 'axis') : [0, 0, 1]), c = center ? P(center, 'center') : [0, 0, 0];
    var t = deg * Math.PI / 180, cs = Math.cos(t), sn = Math.sin(t), k = 1 - cs, x = a[0], y = a[1], z = a[2];
    var r = [cs + x * x * k, x * y * k - z * sn, x * z * k + y * sn,
             y * x * k + z * sn, cs + y * y * k, y * z * k - x * sn,
             z * x * k - y * sn, z * y * k + x * sn, cs + z * z * k];
    return M.about(r, c);
  },
  scaling: function (s, center) {
    var f = typeof s === 'number' ? [s, s, s] : P(s, 'scale');
    return M.about([f[0], 0, 0, 0, f[1], 0, 0, 0, f[2]], center ? P(center, 'center') : [0, 0, 0]);
  },
  mirroring: function (origin, normal) {
    var n = V.unit(P(normal, 'normal')), o = P(origin, 'origin');
    var r = [1 - 2 * n[0] * n[0], -2 * n[0] * n[1], -2 * n[0] * n[2],
             -2 * n[1] * n[0], 1 - 2 * n[1] * n[1], -2 * n[1] * n[2],
             -2 * n[2] * n[0], -2 * n[2] * n[1], 1 - 2 * n[2] * n[2]];
    return M.about(r, o);
  },
  // A 3 x 3 linear part about a fixed point c: x -> R (x - c) + c.
  about: function (r, c) {
    var t = [c[0] - (r[0] * c[0] + r[1] * c[1] + r[2] * c[2]),
             c[1] - (r[3] * c[0] + r[4] * c[1] + r[5] * c[2]),
             c[2] - (r[6] * c[0] + r[7] * c[1] + r[8] * c[2])];
    return [r[0], r[1], r[2], t[0], r[3], r[4], r[5], t[1], r[6], r[7], r[8], t[2], 0, 0, 0, 1];
  },
  times: function (a, b) {
    var out = [];
    for (var i = 0; i < 4; i++) for (var j = 0; j < 4; j++) {
      var s = 0;
      for (var k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
      out.push(s);
    }
    return out;
  }
};

// ---- commands: a line, then the inputs a waiting command asks for
function input(x) {
  if (typeof x === 'string') return x.toLowerCase() === 'enter' ? { enter: true } : { text: x };
  if (typeof x === 'number') return { text: fmt(x) };
  if (Array.isArray(x)) return { point: P(x) };
  if (x && typeof x === 'object') {
    if ('object' in x) return { object: one(x.object, 'object'), end: x.end || '' };
    if ('select' in x) return { select: ids(x.select, 'select') };
    if ('edge' in x || 'face' in x) {
      var key = 'edge' in x ? 'edge' : 'face', v = x[key];
      if (Array.isArray(v) && v.length === 2) return key === 'edge' ? { edge: [one(v[0]), v[1]] } : { face: [one(v[0]), v[1]] };
      return key === 'edge' ? { edge: [one(x.id), v] } : { face: [one(x.id), v] };
    }
    if ('parts' in x) return { parts: x.parts };
    if ('point' in x) return { point: P(x.point) };
    if ('text' in x || 'enter' in x || 'line' in x) return x;
  }
  throw new Error('a command input is a word ("Enter", "Yes"), a number, a point [x, y, z], {object: id}, {edge: [id, i]}, {face: [id, i]} or {select: [ids]}; got ' + JSON.stringify(x));
}
function command(line) {
  var steps = [{ line: String(line) }];
  for (var i = 1; i < arguments.length; i++) steps.push(input(arguments[i]));
  return R(H.drive(steps));
}
function drive(steps) { return R(H.drive(steps)); }
// A command started with exactly these objects selected (none: nothing selected), then its inputs.
function onSelected(list, line) {
  var steps = [{ select: list }, { line: line }];
  for (var i = 2; i < arguments.length; i++) steps.push(input(arguments[i]));
  return drive(steps);
}
function parts(id, kind, indices, mode) { return { parts: { id: one(id), kind: kind, indices: [].concat(indices), mode: mode || 'set' } }; }

// ---- reading
function row(id) { return plain(H.info(one(id))); }
function objects(filter) {
  var f = opts(filter), all = plain(H.scene());
  function like(text, pattern) {
    if (pattern === undefined) return true;
    if (pattern instanceof RegExp) return pattern.test(text || '');
    var re = new RegExp('^' + String(pattern).replace(/[.+^${}()|[\]\\]/g, '\\$&').replace(/\*/g, '.*').replace(/\?/g, '.') + '$', 'i');
    return re.test(text || '');
  }
  return all.filter(function (o) {
    // card 77H: kind also matches the family (curve, surface, polysurface, mesh, subd, point ...)
    return like(o.name, f.name) && like(o.layer, f.layer) && (like(o.kind, f.kind) || like(o.family, f.kind)) &&
      (f.tag === undefined || (o.tags || []).indexOf(f.tag) >= 0);
  });
}
function bbox(x) {
  var lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
  ids(x).forEach(function (id) {
    var o = H.info(id);
    if (!o.min) return;
    for (var k = 0; k < 3; k++) { lo[k] = Math.min(lo[k], o.min[k]); hi[k] = Math.max(hi[k], o.max[k]); }
  });
  if (lo[0] === Infinity) throw new Error('bbox: these objects have no box');
  return { min: lo, max: hi, size: V.sub(hi, lo), center: V.lerp(lo, hi, 0.5) };
}
function measure(x, key) {
  var total = 0;
  ids(x).forEach(function (id) {
    var o = H.info(id);
    if (typeof o[key] !== 'number') throw new Error(key + ': object ' + id + ' (' + o.kind + ') has none');
    total += o[key];
  });
  return total;
}

// ---- the library
var dn = {
  // points, vectors, planes
  point: V.point, vector: V.vector, add: V.add, sub: V.sub, mul: V.mul, dot: V.dot, cross: V.cross,
  length: V.length, unit: V.unit, distance: V.distance, lerp: V.lerp, polar: V.polar, rad: V.rad, deg: V.deg,
  range: V.range, linspace: V.linspace, plane: V.plane,
  units: function () { return H.unitName(); },
  tolerance: function () { return H.tolerance(); },

  // curves
  points: function (list) { return R(H.make({ type: 'points', points: list.map(function (p) { return P(p); }) })); },
  line: function (a, b) { return R(H.make({ type: 'line', from: P(a, 'from'), to: P(b, 'to') })); },
  polyline: function (list, o) { return R(H.make({ type: 'polyline', points: list.map(function (p) { return P(p); }), closed: !!opts(o).closed })); },
  rectangle: function (corner, width, height, o) {
    var pl = V.plane(corner, opts(o).normal, opts(o).xaxis), c = P(corner, 'corner');
    if (opts(o).center) c = V.sub(c, V.add(V.mul(pl.x, width / 2), V.mul(pl.y, height / 2)));
    var a = c, b = V.add(a, V.mul(pl.x, num(width, 'width'))), d = V.add(a, V.mul(pl.y, num(height, 'height')));
    return dn.polyline([a, b, V.add(b, V.sub(d, a)), d], { closed: true });
  },
  polygon: function (center, radius, sides, o) {
    var pl = V.plane(center, opts(o).normal, opts(o).xaxis), list = [];
    for (var i = 0; i < sides; i++) {
      var t = 2 * Math.PI * i / sides + V.rad(opts(o).rotate || 0);
      list.push(V.add(pl.origin, V.add(V.mul(pl.x, radius * Math.cos(t)), V.mul(pl.y, radius * Math.sin(t)))));
    }
    return dn.polyline(list, { closed: true });
  },
  circle: function (center, radius, o) {
    return R(H.make({ type: 'circle', center: P(center, 'center'), radius: num(radius, 'radius'), normal: opts(o).normal ? P(opts(o).normal) : [0, 0, 1], xaxis: opts(o).xaxis ? P(opts(o).xaxis) : undefined }));
  },
  arc: function (center, radius, start, end, o) {
    return R(H.make({ type: 'arc', center: P(center, 'center'), radius: num(radius, 'radius'), start: num(start, 'start'), end: num(end, 'end'), normal: opts(o).normal ? P(opts(o).normal) : [0, 0, 1], xaxis: opts(o).xaxis ? P(opts(o).xaxis) : undefined }));
  },
  arc3: function (a, through, b) { return R(H.make({ type: 'arc3', start: P(a, 'start'), through: P(through, 'through'), end: P(b, 'end') })); },
  interpCurve: function (list, o) { return R(H.make({ type: 'interp', points: list.map(function (p) { return P(p); }), closed: !!opts(o).closed, degree: opts(o).degree || 3 })); },
  curve: function (list, o) {
    o = opts(o);
    return R(H.make({ type: 'nurbs', points: list.map(function (p) { return P(p); }), degree: o.degree || 3, weights: o.weights, knots: o.knots, closed: !!o.closed }));
  },

  // surfaces and meshes
  surface: function (grid, o) {
    o = opts(o);
    return R(H.make({ type: 'surface', points: grid.map(function (r) { return r.map(function (p) { return P(p); }); }), degree_u: o.degreeU || 3, degree_v: o.degreeV || 3, weights: o.weights }));
  },
  planarSurface: function (curves) { return onSelected(ids(curves, 'curves'), 'PlanarSrf', 'Enter'); },
  mesh: function (vertices, faces) { return R(H.make({ type: 'mesh', vertices: vertices.map(function (p) { return P(p); }), faces: faces })); },

  // solids
  box: function (a, b) {
    var lo, hi;
    if (a && !Array.isArray(a) && typeof a === 'object' && a.size) {
      var s = P(a.size, 'size');
      lo = a.center ? V.sub(P(a.center, 'center'), V.mul(s, 0.5)) : P(a.min || [0, 0, 0], 'min');
      hi = V.add(lo, s);
    } else {
      var p = P(a, 'min'), q = P(b, 'max');
      lo = [Math.min(p[0], q[0]), Math.min(p[1], q[1]), Math.min(p[2], q[2])];
      hi = [Math.max(p[0], q[0]), Math.max(p[1], q[1]), Math.max(p[2], q[2])];
    }
    if (!(hi[0] > lo[0] && hi[1] > lo[1] && hi[2] > lo[2])) throw new Error('box: its size is 0 in some direction');
    return command('Box ' + pt(lo) + ' ' + pt([hi[0], hi[1], lo[2]]) + ' ' + fmt(hi[2] - lo[2]));
  },
  sphere: function (center, radius) { return command('Sphere ' + pt(center, 'center') + ' ' + fmt(num(radius, 'radius'))); },
  cylinder: function (base, radius, height) {
    if (Array.isArray(height)) return command('Cylinder DirectionConstraint=None ' + pt(base, 'base') + ' ' + fmt(num(radius, 'radius')) + ' ' + pt(height, 'top'));
    return command('Cylinder ' + pt(base, 'base') + ' ' + fmt(num(radius, 'radius')) + ' ' + fmt(num(height, 'height')));
  },
  cone: function (base, radius, height) {
    if (Array.isArray(height)) return command('Cone ' + pt(base, 'base') + ' ' + fmt(num(radius, 'radius')) + ' ' + pt(height, 'tip'));
    return command('Cone ' + pt(base, 'base') + ' ' + fmt(num(radius, 'radius')) + ' ' + fmt(num(height, 'height')));
  },
  torus: function (center, radius, tube) { return command('Torus ' + pt(center, 'center') + ' ' + fmt(num(radius, 'radius')) + ' ' + fmt(num(tube, 'tube'))); },
  pipe: function (curves, radius, o) {
    o = opts(o);
    var r1 = num(radius, 'radius'), r2 = o.endRadius === undefined ? r1 : num(o.endRadius, 'endRadius');
    return onSelected(ids(curves, 'curves'), 'Pipe Cap=' + (o.cap || 'Flat'), fmt(r1), fmt(r2), 'Enter');
  },

  // making surfaces and solids from curves, booleans, fillets
  extrude: function (curves, by, o) {
    o = opts(o);
    var line = 'ExtrudeCrv Solid=' + yesNo(o.solid !== false) + ' BothSides=' + yesNo(!!o.bothSides) + ' DeleteInput=' + yesNo(!!o.deleteInput);
    if (Array.isArray(by)) {
      var v = P(by, 'direction');
      return onSelected(ids(curves, 'curves'), line, 'Direction', [0, 0, 0], v, fmt(V.length(v)));
    }
    return onSelected(ids(curves, 'curves'), line, fmt(num(by, 'distance')));
  },
  revolve: function (curves, axisFrom, axisTo, o) {
    var a = opts(o).angle === undefined ? 360 : num(opts(o).angle, 'angle');
    return onSelected(ids(curves, 'curves'), 'Revolve', P(axisFrom, 'axis start'), P(axisTo, 'axis end'), fmt(a));
  },
  loft: function (curves, o) {
    o = opts(o);
    return onSelected(ids(curves, 'curves'), 'Loft Style=' + (o.style || 'Normal') + ' Closed=' + yesNo(!!o.closed), 'Enter');
  },
  sweep1: function (rail, profiles, o) {
    var steps = [{ select: [] }, { line: 'Sweep1' + (opts(o).frame ? ' Frame=' + opts(o).frame : '') }, { object: one(rail, 'rail') }];
    ids(profiles, 'profiles').forEach(function (p) { steps.push({ object: p }); });
    steps.push({ enter: true }, { enter: true });
    return drive(steps);
  },
  sweep2: function (rail1, rail2, profiles) {
    var steps = [{ select: [] }, { line: 'Sweep2' }, { object: one(rail1, 'rail1') }, { object: one(rail2, 'rail2') }];
    ids(profiles, 'profiles').forEach(function (p) { steps.push({ object: p }); });
    steps.push({ enter: true }, { enter: true });
    return drive(steps);
  },
  union: function (solids) { return onSelected(ids(solids, 'solids'), 'BooleanUnion DeleteInput=Yes'); },
  difference: function (from, cutters) {
    return onSelected(ids(from, 'from'), 'BooleanDifference DeleteInput=Yes', { select: ids(cutters, 'cutters') }, 'Enter');
  },
  intersection: function (a, b) {
    return onSelected(ids(a, 'first'), 'BooleanIntersection DeleteInput=Yes', { select: ids(b, 'second') }, 'Enter');
  },
  join: function (objs) { return onSelected(ids(objs), 'Join'); },
  cap: function (objs) { return onSelected(ids(objs), 'Cap'); },
  explode: function (objs) { return onSelected(ids(objs), 'Explode'); },
  fillet: function (solid, edges, radius) {
    var id = one(solid, 'solid'), steps = [{ select: [] }, { line: 'FilletEdge Radius=' + fmt(num(radius, 'radius')) }];
    [].concat(edges).forEach(function (e) { steps.push({ edge: [id, e] }); });
    steps.push({ enter: true });
    return drive(steps);
  },
  chamfer: function (solid, edges, distance) {
    var id = one(solid, 'solid'), steps = [{ select: [] }, { line: 'ChamferEdge Style=Equal Distance=' + fmt(num(distance, 'distance')) }];
    [].concat(edges).forEach(function (e) { steps.push({ edge: [id, e] }); });
    steps.push({ enter: true });
    return drive(steps);
  },
  offsetSurface: function (objs, distance, o) {
    o = opts(o);
    return onSelected(ids(objs), 'OffsetSrf Solid=' + yesNo(!!o.solid) + ' BothSides=' + yesNo(!!o.bothSides) + ' DeleteInput=' + yesNo(!!o.deleteInput),
                      fmt(num(distance, 'distance')));
  },
  thicken: function (objs, thickness) { return dn.offsetSurface(objs, thickness, { solid: true, deleteInput: true }); },
  shell: function (solid, openFaces, thickness) {
    var id = one(solid, 'solid'), steps = [{ select: [] }, { line: 'Shell Thickness=' + fmt(num(thickness, 'thickness')) }];
    [].concat(openFaces || []).forEach(function (f) { steps.push({ face: [id, f] }); });
    steps.push({ enter: true });
    return drive(steps);
  },
  pushFace: function (solid, faces, distance, o) { return R(H.pushFace(one(solid, 'solid'), [].concat(faces), num(distance, 'distance'), opts(o).join !== false)); },

  // SubD
  subdBox: function (a, b, o) {
    o = opts(o);
    var p = P(a, 'min'), q = P(b, 'max');
    return command('SubDBox XFaces=' + (o.xFaces || 2) + ' YFaces=' + (o.yFaces || 2) + ' ZFaces=' + (o.zFaces || 2) + ' ' + pt(p) + ' ' + pt([q[0], q[1], p[2]]) + ' ' + fmt(q[2] - p[2]));
  },
  toSubD: function (objs, o) { return onSelected(ids(objs), 'ToSubD Corners=' + (opts(o).sharp ? 'Sharp' : 'Smooth') + ' DeleteInput=Yes'); },
  extrudeSubD: function (subd, faces, distance) {
    return drive([{ select: [] }, parts(subd, 'face', faces), { line: 'ExtrudeSubD Mode=Region Direction=Normal ' + fmt(num(distance, 'distance')) }]);
  },
  crease: function (subd, edges) { return drive([{ select: [] }, parts(subd, 'edge', edges), { line: 'Crease' }, { enter: true }]); },
  toNurbs: function (objs) { return onSelected(ids(objs), 'ToNURBS DeleteInput=Yes'); },
  // Roadmap item 10: a mesh of triangles with no way of generating it left to follow (a scan, a sculpt, three.js
  // vertices moved by hand) made again as NURBS: QuadRemesh into quads, a SubD of those, the SubD's NURBS, each by its
  // command, and how far the mesh's own vertices lie from what was made.
  rebuildMesh: function (objs, o) {
    o = opts(o);
    var as = o.as === undefined ? 'nurbs' : String(o.as).toLowerCase();
    if (as !== 'nurbs' && as !== 'subd') throw new Error("dn.rebuildMesh: as is 'nurbs' (the default) or 'subd'; got " + JSON.stringify(o.as));
    var list = ids(objs), out = { made: [], removed: [], parts: [] };
    if (!list.length) throw new Error('dn.rebuildMesh: give a mesh (or several)');
    list.forEach(function (id) {
      var before = plain(H.meshOff(id, [], 1));   // throws when it is not a mesh
      var quads = o.quads === undefined ? Math.max(200, Math.min(2000, Math.round(before.faces / 4))) : Math.round(num(o.quads, 'dn.rebuildMesh: quads'));
      if (!(quads >= 20)) throw new Error('dn.rebuildMesh: quads is a number from 20 up');
      var q = drive([{ select: [id] }, { line: 'QuadRemesh TargetQuadCount=' + quads + ' AdaptiveSize=' + (o.adaptive === undefined ? 50 : num(o.adaptive, 'dn.rebuildMesh: adaptive')) +
                     ' DetectHardEdges=' + yesNo(o.hardEdges !== false) + ' Symmetry=None Output=SubD DeleteInput=No' }, { enter: true }]);
      if (!q.made.length) throw new Error('dn.rebuildMesh: QuadRemesh made nothing of mesh ' + id);
      var made = q.made;
      // The SubD's smooth surface lies inside its net of quads: its control points are moved until the surface lies on
      // the mesh (ProjectToTarget, the net kept as it is: one projection, no further level).
      if (o.fit !== false) {
        var f = onSelected(made, 'ProjectToTarget Iterations=1 Smooth=0.1 Direction=ClosestPoint Remesh=No Fair=0 KeepCreases=Yes KeepMirror=No Hold=None Target=' + id);
        if (f.ids.length) made = f.ids;
      }
      if (as === 'nurbs') {
        var n = onSelected(made, 'ToNURBS DeleteInput=Yes');
        if (!n.made.length) throw new Error('dn.rebuildMesh: the SubD of mesh ' + id + ' could not be made NURBS');
        made = n.made;
      }
      var off = plain(H.meshOff(id, made, o.check === undefined ? 2000 : num(o.check, 'dn.rebuildMesh: check')));
      var part = { from: id, ids: made, as: as, quads: quads, checked: off.checked };
      if (off.deviation !== undefined) part.deviation = off.deviation;
      out.parts.push(part);
      out.made = out.made.concat(made);
      if (!o.keep) { H.remove([id]); out.removed.push(id); }
    });
    var r = R({ made: out.made, removed: out.removed });
    r.parts = out.parts;
    r.deviation = out.parts.reduce(function (m, p) { return p.deviation === undefined ? m : Math.max(m, p.deviation); }, 0);
    return r;
  },

  // transforms (exact: by a matrix; copy: true leaves the objects and makes moved copies)
  transform: function (objs, matrix, o) {
    if (!Array.isArray(matrix) || matrix.length !== 16) throw new Error('transform: a 4 x 4 matrix as 16 numbers, row by row');
    return R(H.xform(ids(objs), matrix, !!opts(o).copy));
  },
  move: function (objs, by, o) { return dn.transform(objs, M.translation(by), o); },
  copy: function (objs, by) { return dn.transform(objs, M.translation(by || [0, 0, 0]), { copy: true }); },
  rotate: function (objs, degrees, o) { o = opts(o); return dn.transform(objs, M.rotation(num(degrees, 'degrees'), o.axis, o.center), o); },
  scale: function (objs, factor, o) { o = opts(o); return dn.transform(objs, M.scaling(factor, o.center), o); },
  mirror: function (objs, origin, normal, o) { return dn.transform(objs, M.mirroring(origin, normal), o); },
  array: function (objs, count, step, o) {
    o = opts(o);
    var list = ids(objs), made = [];
    var n2 = o.count2 || 1, s2 = o.step2 ? P(o.step2, 'step2') : [0, 0, 0], n3 = o.count3 || 1, s3 = o.step3 ? P(o.step3, 'step3') : [0, 0, 0];
    var s1 = P(step, 'step');
    for (var k = 0; k < n3; k++) for (var j = 0; j < n2; j++) for (var i = 0; i < count; i++) {
      if (i === 0 && j === 0 && k === 0) continue;
      var v = V.add(V.add(V.mul(s1, i), V.mul(s2, j)), V.mul(s3, k));
      made = made.concat(dn.copy(list, v).made);
    }
    return R({ made: made });
  },
  arrayPolar: function (objs, count, o) {
    o = opts(o);
    var list = ids(objs), made = [], total = o.angle === undefined ? 360 : o.angle;
    var stepDeg = Math.abs(total - 360) < 1e-9 ? 360 / count : total / Math.max(1, count - 1);
    for (var i = 1; i < count; i++) made = made.concat(dn.transform(list, M.rotation(stepDeg * i, o.axis, o.center), { copy: true }).made);
    return R({ made: made });
  },
  remove: function (objs) { return R(H.remove(ids(objs))); },
  matrix: M,

  // reading
  get: function (id) { return row(id); },
  objects: objects,
  find: function (name) { var l = objects({ name: name }); return l.length ? l[0] : null; },
  bbox: bbox,
  volume: function (x) { return measure(x, 'volume'); },
  area: function (x) { return measure(x, 'area'); },
  curveLength: function (x) { return measure(x, 'length'); },
  // evaluating (card 38A): curves and surfaces read at a parameter, a length or a point
  curveAt: function (c, t, o) { return plain(H.curveAt(one(c, 'curveAt'), num(t, 't'), !!opts(o).normalized)); },
  curveDomain: function (c) { return plain(H.curveDomain(one(c, 'curveDomain'))); },
  pointAtLength: function (c, s) { var id = one(c, 'pointAtLength'); return plain(H.curveAt(id, H.curveLengthParam(id, num(s, 'length'), false), false)); },
  // Card 77H (58J): a curve divided into equal lengths: count pieces (count + 1 points, count on a closed curve), or pieces
  // `length` long from its start (the last piece shorter). Each point {point, tangent, t, length}: length from the start.
  divide: function (c, count) {
    var id = one(c, 'divide'), n = Math.round(num(count, 'count'));
    if (n < 1) throw new Error('dn.divide: count is 1 or more; got ' + count);
    var dom = plain(H.curveDomain(id)), total = H.curveLengthParam(id, dom[1], true), closed = !!H.info(id).closed, out = [];
    for (var i = 0; i <= n; i++) {
      if (closed && i === n) break;
      var s = total * i / n, e = plain(H.curveAt(id, i === n ? dom[1] : H.curveLengthParam(id, s, false), false));
      e.length = s; out.push(e);
    }
    return out;
  },
  divideLength: function (c, length) {
    var id = one(c, 'divideLength'), step = num(length, 'length');
    if (!(step > 0)) throw new Error('dn.divideLength: the length is above 0; got ' + length);
    var dom = plain(H.curveDomain(id)), total = H.curveLengthParam(id, dom[1], true), out = [];
    if (total / step > 100000) throw new Error('dn.divideLength: ' + Math.round(total / step) + ' points (more than 100000): is the length in the model\'s units (' + H.unitName() + ')?');
    for (var s = 0; s <= total * (1 + 1e-12); s += step) {
      var e = plain(H.curveAt(id, H.curveLengthParam(id, Math.min(s, total), false), false));
      e.length = Math.min(s, total); out.push(e);
    }
    return out;
  },
  lengthAt: function (c, t) { return H.curveLengthParam(one(c, 'lengthAt'), num(t, 't'), true); },
  surfaceAt: function (s, u, v, o) { o = opts(o); return plain(H.surfaceAt(one(s, 'surfaceAt'), num(u, 'u'), num(v, 'v'), !!o.normalized, o.face || 0)); },
  surfaceDomain: function (s, o) { return plain(H.surfaceDomain(one(s, 'surfaceDomain'), opts(o).face || 0)); },
  closestPoint: function (x, p) { return plain(H.closestPoint(one(x, 'closestPoint'), P(p, 'the point'))); },
  section: function (x, plane) { return plain(H.section(one(x, 'section'), plane || {})); },
  isocurve: function (s, dir, t, o) { o = opts(o); return R(H.isocurve(one(s, 'isocurve'), String(dir), num(t, 't'), !!o.normalized, o.face || 0)); },
  faces: function (id, o) { return plain(H.parts(one(id), 'faces', opts(o).where === undefined ? null : opts(o).where)); },
  edges: function (id, o) { return plain(H.parts(one(id), 'edges', opts(o).where === undefined ? null : opts(o).where)); },
  vertices: function (id, o) { return plain(H.parts(one(id), 'vertices', opts(o).where === undefined ? null : opts(o).where)); },
  // Card 77H (58J): random numbers that come out the same for the same seed (Math.random differs every run): r() in
  // [0, 1), r.range(a, b), r.int(a, b) (both ends), r.pick(list), r.shuffle(list) (a shuffled copy), r.point(min, max).
  random: function (seed) {
    var st = (Math.floor(seed === undefined ? 1 : num(seed, 'seed')) ^ 0x9e3779b9) >>> 0;
    function r() {
      st = (st + 0x6d2b79f5) >>> 0;
      var t = st;
      t = Math.imul(t ^ (t >>> 15), t | 1);
      t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    }
    r.range = function (a, b) { return a + (b - a) * r(); };
    r.int = function (a, b) { return Math.floor(a + (b - a + 1) * r()); };
    r.pick = function (list) { return list[Math.floor(r() * list.length)]; };
    r.shuffle = function (list) { var a = plain(list).slice(); for (var i = a.length - 1; i > 0; i--) { var j = Math.floor(r() * (i + 1)), x = a[i]; a[i] = a[j]; a[j] = x; } return a; };
    r.point = function (lo, hi) { lo = P(lo, 'min'); hi = P(hi, 'max'); return [r.range(lo[0], hi[0]), r.range(lo[1], hi[1]), r.range(lo[2], hi[2])]; };
    return r;
  },
  selected: function () { return objects().filter(function (o) { return o.selected; }); },

  // names, layers, groups
  name: function (objs, name) { return R(H.set(ids(objs), { name: String(name) })); },
  layer: function (name, o) { return H.layer(String(name), opts(o)); },
  setLayer: function (objs, layer) { return R(H.set(ids(objs), { layer: String(layer) })); },
  color: function (objs, rgb) { return R(H.set(ids(objs), { color: rgb })); },
  hide: function (objs) { return R(H.set(ids(objs), { hidden: true })); },
  show: function (objs) { return R(H.set(ids(objs), { hidden: false })); },
  lock: function (objs) { return R(H.set(ids(objs), { locked: true })); },
  unlock: function (objs) { return R(H.set(ids(objs), { locked: false })); },
  tag: function (objs, tags) { return R(H.set(ids(objs), { tags: [].concat(tags) })); },
  group: function (objs, name) { return H.group(ids(objs), name ? String(name) : ''); },
  // Card 39Z: deleting is basic (the chair test reached for dn.delete and found dn.command('Delete')).
  'delete': function (objs) {
    var list = ids(objs, 'objects');
    if (!list.length) throw new Error('delete: no objects given');
    return onSelected(list, 'Delete');
  },

  // calls: any command line with its inputs, the selection, intents, node graphs, checks, other tools
  command: command,
  select: function (objs) { H.select(objs === undefined || objs === null ? [] : ids(objs)); return true; },
  intent: function (args) { return R(H.tool('intent', args)); },
  nodes: function (args) { return R(H.tool('nodes', args)); },
  check: function (args) { var a = opts(args); a.cmd = 'check'; return H.request(a); },
  tool: function (name, args) { return R(H.tool(String(name), opts(args))); }
};
// The render window from a script: each call is kept and done by the window after the script has ended (in order).
(function () {
  var builtin = { studio: 'Studio', daylight: 'Daylight', waterfront: 'Waterfront', night: 'Night' };
  function scene(req, what) {
    if (what === undefined || what === null || what === '') return req;
    var t = String(what), b = builtin[t.trim().toLowerCase()];
    if (b) req.scene = b; else req.code = t;
    return req;
  }
  function send(op, o) { var r = Object.assign({}, opts(o)); r.op = op; return H.render(r); }
  dn.render = {
    open: function (what) { return H.render(scene({ op: 'open' }, what)); },
    scene: function (what) { return H.render(scene({ op: 'set_scene' }, what)); },
    material: function (objs, material, o) {
      var r = Object.assign({}, opts(o)); r.op = 'material';
      if (objs === 'selected') r.selection = objs; else r.ids = ids(objs, 'objects');
      if (material && typeof material === 'object') Object.assign(r, material); else if (material !== undefined && material !== null) r.material = String(material);
      return H.render(r);
    },
    environment: function (path, o) { var r = Object.assign({}, opts(o)); r.op = 'environment'; r.path = path ? String(path) : 'none'; return H.render(r); },
    camera: function (o) { return send('camera', typeof o === 'string' ? { view: o } : typeof o === 'boolean' ? { follow: o } : o); },
    play: function (o) { return send('play', o === false ? { on: false } : typeof o === 'string' ? { mode: o } : o); },
    close: function () { return H.render({ op: 'close' }); },
    call: function (o) { return H.render(Object.assign({}, opts(o))); }
  };
})();
// Architecture objects: the intents' architecture ops by name (dn.arch.walls({...}) is dn.intent({op: 'walls', ...})).
dn.arch = {};
['levels', 'walls', 'room', 'door', 'window', 'windows', 'slab', 'stair', 'roof', 'set', 'move', 'delete', 'name_many', 'layout'].forEach(function (op) {
  dn.arch[op] = function (args) { var a = Object.assign({}, opts(args)); a.op = op; return dn.intent(a); };
});
// Card 47A: construction step graphs (docs/commands/tracery.md): read their steps and how each worked out, change them.
dn.tracery = {
  list: function () { return H.tracery('list', '', null); },
  ops: function () { return H.tracery('ops', '', null); },
  get: function (name) { return H.tracery('get', String(name), null); },
  svg: function (name) { return H.tracery('svg', String(name), null); },
  set: function (name, text) { return R(H.tracery('set', String(name), text)); },
  line: function (name, line) { return R(H.tracery('line', String(name), String(line))); },
  root: function (name, root, value) { return R(H.tracery('root', String(name), { name: String(root), value: value })); },
  remove: function (name, what) { return R(H.tracery('remove', String(name), String(what))); },
  delete: function (name) { return R(H.tracery('delete', String(name), null)); },
  // Card 47C: motifs (docs/commands/tracery.md section 14)
  motifs: function () { return H.tracery('motifs', '', null); },
  motif: function (spec) { return H.tracery('motif', '', spec || {}); },
  design: function (spec, name) { return R(H.tracery('design', String(name || ''), spec || {})); },
  // Card 47B: what a drag does, without a mouse (docs/commands/tracery.md section 13). Points are [x, y] in the graph's
  // plane, as shown for the curve asked for (a copy's key: 'foil#2').
  handles: function (name, key) { return H.tracery('handles', String(name), key === undefined ? null : String(key)); },
  drag: function (name, key, handle, to, o) {
    var d = Object.assign({}, o || {}); d.key = String(key); d.handle = String(handle); d.to = to;
    return R(H.tracery('drag', String(name), d));
  },
  value: function (name, key, handle, value) {
    return R(H.tracery('value', String(name), { key: String(key), handle: String(handle), value: Array.isArray(value) ? value : [value] }));
  },
  hold: function (name, product, hold) { return R(H.tracery('hold', String(name), { product: String(product), hold: String(hold) })); },
  release: function (name, circle, object) { return R(H.tracery('release', String(name), { circle: String(circle), object: String(object) })); },
  chain: function (name, spec) { return R(H.tracery('chain', String(name), spec)); },
  explode: function (name) { return R(H.tracery('explode', String(name), null)); },
  // Card 47D: pattern fields, cut and map (docs/commands/tracery.md section 15)
  field: function (spec, name) { return R(H.tracery('field', String(name || ''), spec || {})); },
  cut: function (name, spec) { return R(H.tracery('cut', String(name || ''), spec || {})); },
  map: function (name, spec) { return R(H.tracery('map', String(name || ''), spec || {})); },
  pattern: function (name) { return H.tracery('pattern', String(name), null); },
  patterns: function () { return H.tracery('patterns', '', null); },
  setPattern: function (name, spec) { return R(H.tracery('patternset', String(name), spec || {})); },
  deletePattern: function (name) { return R(H.tracery('unpattern', String(name), null)); },
  // Card 47E: solids, manufacturing checks, cut lines (docs/commands/tracery.md section 16)
  solid: function (spec, name) { return R(H.tracery('solid', String(name || ''), spec || {})); },
  solids: function () { return H.tracery('solids', '', null); },
  deleteSolid: function (name) { return R(H.tracery('unsolid', String(name), null)); },
  check: function (name, spec) { return H.tracery('check', String(name), spec || {}); },
  cutlines: function (name, spec) { return H.tracery('cutlines', String(name), spec || {}); },
  // Card 47F: the construction plate and its replay, the four-stage spec, the relations (docs/commands/tracery.md section 17)
  plate: function (name, opts) { return H.tracery('plate', String(name || ''), opts || {}); },
  spec: function (name) { return H.tracery('spec', String(name), null); },
  setSpec: function (name, changes) { return R(H.tracery('setspec', String(name), changes || {})); },
  relations: function (name, opts) { return H.tracery('relations', String(name || ''), opts || {}); },
  // Card 48A: arches, the Ionic volute and moulding sections as step graphs (docs/commands/arches_mouldings.md).
  arch: function (name, spec) { return R(H.tracery('set', String(name), { arch: spec || {} })); },
  volute: function (name, spec) { return R(H.tracery('set', String(name), { volute: spec || {} })); },
  moulding: function (name, spec) { return R(H.tracery('set', String(name), { moulding: spec || {} })); }
};
// Card 48B: proportion systems, analysis with a random baseline, control lines as step graphs (docs/commands/proportions.md).
dn.proportions = {
  systems: function () { return H.proportions('systems', {}); },
  system: function (name) { return H.proportions('system', { name: String(name) }); },
  analyze: function (o) { var r = H.proportions('analyze', opts(o)); if (r && r.objects) r.made = r.objects; return r; },
  generate: function (o) { var r = H.proportions('generate', opts(o)); if (r && r.objects) r.made = r.objects; return R(r); },
  example: function (name, o) {
    var a = Object.assign({}, opts(o)); a.name = String(name || 'gothic');
    var r = H.proportions('example', a); if (r && r.objects) r.made = r.objects; return r;
  },
  // Card 48D: dynamic symmetry, root rectangles and armatures (docs/commands/proportions.md section 10).
  armatures: function () { return H.proportions('armatures', {}); },
  dynamic: function (o) { return H.proportions('dynamic', opts(o)); },
  armature: function (o) {
    var a = Object.assign({}, opts(o)); a.system = 'dynamic';
    var r = H.proportions('generate', a); if (r && r.objects) r.made = r.objects; return R(r);
  },
  compose: function (o) { return H.proportions('compose', opts(o)); }
};
// Card 48C: shape grammars (docs/commands/grammar.md). A derivation is named; calls without a name use the last one.
dn.grammar = {
  grammars: function () { return H.grammar('grammars', {}); },
  grammar: function (name) { return H.grammar('grammar', { name: String(name) }); },
  ops: function () { return H.grammar('ops', {}); },
  check: function (g) { return H.grammar('check', { grammar: g }); },
  derive: function (g, o) { var a = Object.assign({}, opts(o)); a.grammar = g; return H.grammar('derive', a); },
  start: function (g, o) { var a = Object.assign({}, opts(o)); a.grammar = g; var r = H.grammar('start', a); if (r && r.objects) r.made = r.objects; return R(r); },
  step: function (name, o) { var a = Object.assign({}, opts(o)); if (name) a.name = String(name); var r = H.grammar('step', a); if (r && r.objects) r.made = r.objects; return R(r); },
  run: function (name, count) { var a = { count: count === undefined ? 0 : count }; if (name) a.name = String(name); var r = H.grammar('run', a); if (r && r.objects) r.made = r.objects; return R(r); },
  undo: function (name, count) { var a = { count: count === undefined ? 1 : count }; if (name) a.name = String(name); return R(H.grammar('undo', a)); },
  rule: function (name, rule) { var a = { rule: rule }; if (name) a.name = String(name); return R(H.grammar('rule', a)); },
  set: function (name, o) { var a = Object.assign({}, opts(o)); if (name) a.name = String(name); return R(H.grammar('set', a)); },
  get: function (name) { return H.grammar('get', name ? { name: String(name) } : {}); },
  list: function () { return H.grammar('list', {}); },
  replay: function (name) { return H.grammar('replay', name ? { name: String(name) } : {}); },
  svg: function (name, o) { var a = Object.assign({}, opts(o)); if (name) a.name = String(name); return H.grammar('svg', a).svg; },
  remove: function (name) { return R(H.grammar('delete', name ? { name: String(name) } : {})); }
};
// Card 49A: architectural styles as data (describe_style, find_styles): dn.style('classical') is the whole style as an
// object (its layers; lengths in metres), dn.styles('pilotis') the matching ones as text.
dn.style = function (name, o) {
  var a = Object.assign({}, opts(o)); a.format = 'json';
  if (typeof name === 'object' && name !== null) a.style = JSON.stringify(name); else a.name = String(name);
  var r = dn.tool('describe_style', a);
  var t = typeof r === 'string' ? r : (r && r.text) || '';
  try { return JSON.parse(t); } catch (e) { throw new Error('dn.style: ' + t); }
};
dn.styles = function (query, o) { var a = Object.assign({}, opts(o)); a.query = String(query || ''); var r = dn.tool('find_styles', a); return typeof r === 'string' ? r : (r && r.text) || ''; };

// Card THREE-JS (docs/commands/three_js_scripts.md): three.js r187's core as the global THREE, loaded the first time a
// script reads it (H.three: the ES2016 module, once per engine), then a plain value; a script that sets THREE itself
// keeps its own. dn.addThree turns its meshes into mesh objects (code/CodeThree.h).
// Card THREE-JS2 (docs/commands/three_js_scripts_2.md): a geometry's own moves and turns after it was made
// (translate, rotateX, scale, center, applyMatrix4 ...) are kept beside it, so as: 'nurbs' can follow them.
function threeTrack(m) {
  var B = m.BufferGeometry && m.BufferGeometry.prototype;
  if (!B || B.__dnTracked) return;
  var apply = B.applyMatrix4, copy = B.copy, setAttribute = B.setAttribute;
  Object.defineProperty(B, '__dnTracked', { value: true });
  // Roadmap item 10: vertices moved by hand are also seen when the script does not say needsUpdate (setX, or numbers
  // written into the array): a number worked out of every coordinate when the geometry sets its vertices, kept beside
  // it and worked out again when dn.addThree reads it. (Before, such a ball was made as the exact ball it no longer was.)
  function sumOf(g) {
    var pos = g.getAttribute ? g.getAttribute('position') : null, a = pos && pos.array, s = 0;
    if (!a) return 0;
    for (var i = 0, n = a.length; i < n; i++) s += a[i] * ((i % 251) + 1);
    return s;
  }
  function mark(g, v) { Object.defineProperty(g, '__dnSum', { value: v, writable: true, configurable: true }); }
  function asMade(g) { return g.__dnSum === undefined || g.__dnSum === sumOf(g); }
  Object.defineProperty(B, '__dnAsMade', { value: function () { return asMade(this); } });
  B.setAttribute = function (name, attribute) {
    var r = setAttribute.call(this, name, attribute);
    if (name === 'position' && this.__dnSum === undefined) mark(this, sumOf(this));
    return r;
  };
  B.applyMatrix4 = function (matrix) {
    var was = asMade(this);
    var r = apply.call(this, matrix), prev = this.__dnApplied;
    mark(this, was ? sumOf(this) : NaN);
    var acc = prev ? new m.Matrix4().multiplyMatrices(matrix, prev) : matrix.clone();
    Object.defineProperty(this, '__dnApplied', { value: acc, writable: true, configurable: true });
    var pos = this.getAttribute('position');
    Object.defineProperty(this, '__dnVersion', { value: pos ? pos.version : 0, writable: true, configurable: true });
    return r;
  };
  B.copy = function (source) {
    var r = copy.call(this, source);
    mark(this, asMade(source) ? sumOf(this) : NaN);
    if (source.__dnApplied) Object.defineProperty(this, '__dnApplied', { value: source.__dnApplied.clone(), writable: true, configurable: true });
    var pos = this.getAttribute('position'), sp = source.getAttribute('position');
    Object.defineProperty(this, '__dnVersion', { value: pos && sp && sp.version === (source.__dnVersion || 0) ? pos.version : -1, writable: true, configurable: true });
    return r;
  };
}
(function () {
  var plainValue = function (v) { Object.defineProperty(global, 'THREE', { value: v, writable: true, configurable: true, enumerable: false }); };
  Object.defineProperty(global, 'THREE', {
    configurable: true, enumerable: false,
    get: function () { var m = H.three(); threeTrack(m); plainValue(m); return m; },
    set: plainValue
  });
})();
function threeColour(c, what) {
  if (c === undefined || c === null) return null;
  if (typeof c === 'number' && isFinite(c)) return [(c >> 16) & 255, (c >> 8) & 255, c & 255];
  if (typeof c === 'string') {
    var m = /^\s*#?([0-9a-f]{6})\s*$/i.exec(c);
    if (m) return threeColour(parseInt(m[1], 16));
    return threeColour(new (H.three().Color)(c).getHex());
  }
  if (typeof c === 'object' && c.isColor) return threeColour(c.getHex());
  if (listLike(c)) c = plain(c);
  if (Array.isArray(c) && c.length >= 3 && c.every(function (n) { return typeof n === 'number' && isFinite(n); }))
    return [Math.max(0, Math.min(255, Math.round(c[0]))), Math.max(0, Math.min(255, Math.round(c[1]))), Math.max(0, Math.min(255, Math.round(c[2])))];
  throw new Error(what + ': [r, g, b] (0-255), 0xrrggbb, "#rrggbb" or a THREE.Color; got ' + JSON.stringify(c));
}
function threeMaterialColour(colour, material) {
  if (colour || !material) return colour;
  var m0 = Array.isArray(material) ? material[0] : material;
  return m0 && m0.color && m0.color.isColor && m0.color.getHex() !== 0xffffff ? threeColour(m0.color.getHex()) : null;
}
function threeCopy3(a) {
  var n = a.count, out = new Float32Array(n * 3);
  for (var i = 0; i < n; i++) { out[3 * i] = a.getX(i); out[3 * i + 1] = a.getY(i); out[3 * i + 2] = a.getZ(i); }
  return out;
}
// One mesh as dn.addThree hands it to the host (world matrix applied), or why it is left out (a string).
function threePayload(geom, matrix, name, material, what, colour) {
  var T = H.three();
  if (!geom || !geom.isBufferGeometry) return what + ' (no BufferGeometry)';
  var pos = geom.getAttribute('position');
  if (!pos || pos.count < 3) return what + ' (no triangles)';
  var g = new T.BufferGeometry();
  g.setAttribute('position', new T.BufferAttribute(threeCopy3(pos), 3));
  var nor = geom.getAttribute('normal');
  if (nor && nor.count === pos.count) g.setAttribute('normal', new T.BufferAttribute(threeCopy3(nor), 3));
  if (geom.index) {
    var ix = geom.index, a = new Uint32Array(ix.count);
    for (var i = 0; i < ix.count; i++) a[i] = ix.getX(i);
    g.setIndex(new T.BufferAttribute(a, 1));
  }
  if (!g.getAttribute('normal')) g.computeVertexNormals();
  if (matrix) g.applyMatrix4(matrix);
  return { p: g.getAttribute('position').array.buffer, n: g.getAttribute('normal').array.buffer, i: g.index ? g.index.array.buffer : null,
           flip: !!matrix && matrix.determinant() < 0, name: name || '', color: threeMaterialColour(colour, material) };
}
// Every visible mesh below obj (or obj itself, a BufferGeometry), as payloads; `pick` (card THREE-JS2) takes the ones
// made as NURBS instead (returns true).
function threeCollect(obj, o, colour, pick) {
  var T = H.three(), items = [], skipped = [];
  function add(geom, matrix, name, material, what) {
    if (pick && geom && geom.isBufferGeometry && pick(geom, matrix, name, material, what, threeMaterialColour(colour, material))) return;
    var p = threePayload(geom, matrix, name, material, what, colour);
    if (typeof p === 'string') skipped.push(p); else items.push(p);
  }
  if (obj.isBufferGeometry) {
    add(obj, null, o.name, null, 'the geometry');
  } else {
    obj.updateWorldMatrix(true, true);
    (function walk(x) {
      var label = x.name || x.type;
      if (x.visible === false) { skipped.push(label + ' (hidden)'); return; }
      var name = x.name || o.name;
      if (x.isInstancedMesh) {
        var im = new T.Matrix4();
        for (var k = 0; k < x.count; k++) { x.getMatrixAt(k, im); add(x.geometry, new T.Matrix4().multiplyMatrices(x.matrixWorld, im), name, x.material, label + ' ' + k); }
      } else if (x.isMesh) {
        add(x.geometry, x.matrixWorld, name, x.material, label);
      } else if (x.isLine || x.isPoints || x.isSprite) {
        skipped.push(label + ' (not a mesh)');
      }
      for (var j = 0; j < x.children.length; j++) walk(x.children[j]);
    })(obj);
  }
  return { items: items, skipped: skipped };
}
// Card THREE-JS2: the NURBS side, add-ons and fonts (code/CodeThreeLib.cpp), evaluated the first time one is asked for.
var threeLibrary = null;
function threeLib() {
  if (!threeLibrary) threeTrack(H.three()), threeLibrary = H.threeLib()(global, H, { plain: plain, R: R, note: function (t) { H.note(String(t)); } });
  return threeLibrary;
}
dn.addThree = function (obj, o) {
  o = opts(o);
  var as = o.as === undefined || o.as === null ? 'auto' : o.as;  // the user, 2026-12-16: NURBS by default where exact
  if (as !== 'mesh' && as !== 'nurbs' && as !== 'auto' && as !== 'rebuild') throw new Error("dn.addThree: as is 'auto' (the default), 'nurbs', 'rebuild' or 'mesh'; got " + JSON.stringify(o.as));
  if (!obj || typeof obj !== 'object')
    throw new Error('dn.addThree: give a three.js Mesh, Group, Scene or other Object3D, a BufferGeometry, or a curve; got ' + (obj === null ? 'null' : typeof obj));
  var loose = !(obj.isObject3D || obj.isBufferGeometry);
  var yUp = o.yUp === undefined ? true : !!o.yUp;
  var scale = o.scale === undefined ? 1 : num(o.scale, 'dn.addThree: scale');
  if (!(scale > 0)) throw new Error('dn.addThree: scale is a number above 0');
  var colour = threeColour(o.color, 'dn.addThree: color');
  var layer = o.layer === undefined || o.layer === null ? '' : String(o.layer);
  if (as === 'mesh' && !loose) {
    var c = threeCollect(obj, o, colour, null);
    if (!c.items.length) throw new Error('dn.addThree: no mesh to add' + (c.skipped.length ? ' (left out: ' + c.skipped.slice(0, 5).join(', ') + ')' : ''));
    var r = H.threeMeshes(c.items, { yUp: yUp, scale: scale, layer: layer, group: !o.group ? '' : o.group === true ? '' : String(o.group), grouped: !!o.group });
    r = R(r);
    r.skipped = c.skipped;
    // Card THREE-JS2: the same parts as with as 'auto' / 'nurbs' (one mesh each).
    r.parts = r.made.map(function (id, i) { return { name: c.items.length === r.made.length ? c.items[i].name : '', as: 'mesh', kind: 'mesh', ids: [id], exact: true }; });
    r.meshed = [];
    return r;
  }
  return threeLib().addThree(obj, o, as, { collect: threeCollect, payload: threePayload, colour: colour, yUp: yUp, scale: scale, layer: layer, rebuildMesh: dn.rebuildMesh });
};
// Card THREE-JS2: three.js's add-ons (examples/jsm) and fonts made from the system's.
dn.three = Object.freeze({
  addon: function (name) { return threeLib().addon(name); },
  addons: function () { return threeLib().addons(); },
  font: function (family, o) { return threeLib().font(family, o); }
});
dn.threeFont = dn.three.font;
// Card THREE-JS2: a file read as text or bytes (Full permission only: the host says when it is not allowed).
dn.readText = function (path) { return H.readFile(String(path), false); };
dn.readBytes = function (path) { return H.readFile(String(path), true); };
global.dn = Object.freeze(dn);
})(this);
)DNJS";
}

const std::vector<ApiFunction>& apiFunctions()
{
    static const std::vector<ApiFunction> list = {
        // points
        {"point", "points", "dn.point(x, y, z) / dn.vector(x, y, z)", "A point (or vector) as a plain list [x, y, z]; every function takes [x, y, z], [x, y] (z 0) or {x, y, z}. dn.point also takes one point whole ([x, y, z], {x, y, z}, 'x,y,z' or '(x, y, z)'). It only gives the coordinates: a Point object in the model is dn.points([p]).",
         "const p = dn.point(10, 20, 0);\nreturn p;", false},
        {"add", "points", "dn.add(a, b), dn.sub(a, b), dn.mul(v, s), dn.dot(a, b), dn.cross(a, b), dn.length(v), dn.unit(v), dn.distance(a, b), dn.lerp(a, b, t)",
         "Vector arithmetic on [x, y, z] lists.", "return [dn.add([1, 2, 3], [1, 1, 1]), dn.cross([1, 0, 0], [0, 1, 0]), dn.distance([0, 0, 0], [3, 4, 0])];", false},
        {"polar", "points", "dn.polar(radius, degrees, z?)", "The point at that radius and angle (degrees from +x towards +y) round the origin, at height z.",
         "return dn.polar(100, 90, 5);", false},
        {"range", "points", "dn.range(n) / dn.range(from, to, step), dn.linspace(from, to, count)", "Numbers to loop over: 0 .. n-1, from up to (not including) to, or count numbers from..to evenly.",
         "return [dn.range(4), dn.range(0, 10, 2.5), dn.linspace(0, 1, 5)];", false},
        {"plane", "points", "dn.plane(origin, normal?, xaxis?)", "A plane {origin, x, y, z} (unit axes); normal defaults to +z. rectangle, polygon, circle and arc take normal / xaxis the same way.",
         "return dn.plane([0, 0, 0], [0, 1, 0]);", false},
        {"units", "points", "dn.units(), dn.tolerance()", "The model's units ('Millimeters' ...) and its absolute tolerance.", "return [dn.units(), dn.tolerance()];", false},
        // curves
        {"line", "curves", "dn.line(from, to)", "A line. Returns {id, ids, made, changed, removed} (id: the new curve).", "const l = dn.line([0, 0, 0], [100, 0, 0]);\nreturn l.id;", false},
        {"polyline", "curves", "dn.polyline(points, {closed})", "Straight segments through the points; closed: back to the first.",
         "dn.polyline([[0, 0], [100, 0], [100, 50], [0, 50]], {closed: true});", false},
        {"rectangle", "curves", "dn.rectangle(corner, width, height, {center, normal, xaxis})", "A closed rectangle from its corner (center: true, from its centre) in the XY plane or the plane given.",
         "dn.rectangle([0, 0, 0], 200, 100);\ndn.rectangle([0, 0, 50], 40, 40, {center: true});", false},
        {"polygon", "curves", "dn.polygon(center, radius, sides, {normal, rotate})", "A closed regular polygon, its corners on the radius (rotate: degrees).",
         "dn.polygon([0, 0, 0], 50, 6);", false},
        {"circle", "curves", "dn.circle(center, radius, {normal, xaxis})", "A circle in the XY plane, or square to `normal`.",
         "dn.circle([0, 0, 0], 25);\ndn.circle([0, 0, 0], 10, {normal: [1, 0, 0]});", false},
        {"arc", "curves", "dn.arc(center, radius, startDegrees, endDegrees, {normal, xaxis}), dn.arc3(start, through, end)", "An arc by its centre and angles, or through three points.",
         "dn.arc([0, 0, 0], 50, 0, 90);\ndn.arc3([0, 0, 0], [50, 20, 0], [100, 0, 0]);", false},
        {"interpCurve", "curves", "dn.interpCurve(points, {closed, degree})", "A smooth curve through every point (degree 3, or 1), as InterpCrv makes.",
         "dn.interpCurve([[0, 0, 0], [50, 30, 0], [100, 0, 10], [150, 30, 0]]);", false},
        {"curve", "curves", "dn.curve(controlPoints, {degree, weights, knots, closed})", "A NURBS curve from its control points: degree (default 3), weights (rational), knots (count = points + degree - 1; default clamped uniform), closed (periodic).",
         "dn.curve([[0, 0, 0], [30, 40, 0], [70, -40, 0], [100, 0, 0]], {degree: 3});\ndn.curve([[0, 0, 0], [50, 50, 0], [100, 0, 0]], {degree: 2, weights: [1, 0.7071, 1]});", false},
        {"points", "curves", "dn.points(points)", "Point objects, one per point.", "dn.points([[0, 0, 0], [10, 0, 0], [20, 0, 5]]);", false},
        // surfaces
        {"surface", "surfaces", "dn.surface(grid, {degreeU, degreeV, weights})", "A NURBS surface from a grid of control points (rows of [x, y, z]), degree 3 x 3 by default (lowered when there are too few points).",
         "const g = [];\nfor (let i = 0; i < 5; i++) { const row = []; for (let j = 0; j < 4; j++) row.push([i * 25, j * 25, ((i + j) % 2) * 10]); g.push(row); }\ndn.surface(g);", false},
        {"planarSurface", "surfaces", "dn.planarSurface(curves)", "Flat surfaces bounded by closed planar curves (inner curves make holes), as PlanarSrf.",
         "const o = dn.rectangle([0, 0, 0], 100, 60);\nconst h = dn.circle([50, 30, 0], 10);\ndn.planarSurface([o, h]);", false},
        {"mesh", "surfaces", "dn.mesh(vertices, faces)", "A mesh from vertices [[x, y, z] ...] and faces (3 or 4 vertex indices each).",
         "dn.mesh([[0, 0, 0], [10, 0, 0], [10, 10, 0], [0, 10, 5]], [[0, 1, 2, 3]]);", false},
        // solids
        {"box", "solids", "dn.box(min, max) / dn.box({min | center, size})", "A box between two opposite corners, or from its lowest corner or centre and its size [dx, dy, dz].",
         "dn.box([0, 0, 0], [100, 50, 30]);\ndn.box({center: [0, 0, 100], size: [20, 20, 20]});", false},
        {"sphere", "solids", "dn.sphere(center, radius)", "A solid sphere.", "dn.sphere([0, 0, 0], 25);", false},
        {"cylinder", "solids", "dn.cylinder(base, radius, height | topPoint)", "A solid cylinder standing on its base centre: a height (along +z), or the centre of its top for any direction.",
         "dn.cylinder([0, 0, 0], 10, 50);\ndn.cylinder([100, 0, 0], 5, [150, 0, 20]);", false},
        {"cone", "solids", "dn.cone(base, radius, height | tipPoint)", "A solid cone: base centre and radius, then its height (+z) or its tip.", "dn.cone([0, 0, 0], 20, 40);", false},
        {"torus", "solids", "dn.torus(center, radius, tubeRadius)", "A solid ring in the XY plane.", "dn.torus([0, 0, 0], 40, 8);", false},
        {"pipe", "solids", "dn.pipe(curves, radius, {endRadius, cap})", "A round solid along curves (cap Flat, Round or None).",
         "const c = dn.interpCurve([[0, 0, 0], [40, 20, 10], [80, 0, 20]]);\ndn.pipe(c, 3);", false},
        // operations
        {"extrude", "operations", "dn.extrude(curves, distance | vector, {solid, bothSides, deleteInput})", "Curves extruded straight: a distance along +z or along a vector; solid (default true) caps closed curves.",
         "const r = dn.rectangle([0, 0, 0], 40, 20);\ndn.extrude(r, 30);\nconst c = dn.circle([100, 0, 0], 10);\ndn.extrude(c, [20, 0, 40]);", false},
        {"revolve", "operations", "dn.revolve(curves, axisStart, axisEnd, {angle})", "Profile curves turned round an axis (360 degrees by default).",
         "const p = dn.polyline([[20, 0, 0], [30, 0, 0], [25, 0, 40], [15, 0, 60]]);\ndn.revolve(p, [0, 0, 0], [0, 0, 1]);", false},
        {"loft", "operations", "dn.loft(curves, {style, closed})", "A surface through cross-section curves in the order given (style Normal, Straight, Loose, Tight, Uniform).",
         "const a = dn.circle([0, 0, 0], 30), b = dn.circle([0, 0, 40], 20), c = dn.circle([0, 0, 80], 30);\ndn.loft([a, b, c]);", false},
        {"sweep1", "operations", "dn.sweep1(rail, profiles, {frame})", "Cross-sections swept along one rail.",
         "const rail = dn.line([0, 0, 0], [0, 0, 100]);\nconst p = dn.circle([0, 0, 0], 10);\ndn.sweep1(rail, [p]);", false},
        {"sweep2", "operations", "dn.sweep2(rail1, rail2, profiles)", "Cross-sections swept along two rails (their ends on the rails).",
         "const r1 = dn.line([0, 0, 0], [100, 0, 0]), r2 = dn.line([0, 50, 0], [100, 50, 0]);\nconst p = dn.arc3([0, 0, 0], [0, 25, 15], [0, 50, 0]);\ndn.sweep2(r1, r2, [p]);", false},
        {"union", "operations", "dn.union(solids)", "Overlapping solids joined into one (BooleanUnion); the result's id is the joined solid.",
         "const a = dn.box([0, 0, 0], [20, 20, 20]), b = dn.sphere([20, 20, 20], 10);\nreturn dn.union([a, b]).id;", false},
        {"difference", "operations", "dn.difference(from, cutters)", "Cutters taken away from solids (BooleanDifference); the cutters are used up.",
         "const b = dn.box([0, 0, 0], [100, 100, 20]);\nconst holes = [];\nfor (const x of [25, 75]) for (const y of [25, 75]) holes.push(dn.cylinder([x, y, -1], 5, 22));\ndn.difference(b, holes);", false},
        {"intersection", "operations", "dn.intersection(a, b)", "Only where the two sets of solids overlap (BooleanIntersection).",
         "const a = dn.box([0, 0, 0], [20, 20, 20]), b = dn.sphere([10, 10, 10], 13);\ndn.intersection(a, b);", false},
        {"join", "operations", "dn.join(objects), dn.cap(objects), dn.explode(objects)", "Join curves or surfaces along shared edges; cap planar openings; break into pieces.",
         "const a = dn.line([0, 0, 0], [10, 0, 0]), b = dn.line([10, 0, 0], [10, 10, 0]);\ndn.join([a, b]);", false},
        {"fillet", "operations", "dn.fillet(solid, edges, radius)", "Edges of a solid rounded (FilletEdge; the kernel picked as the command does). Edges are indices from dn.edges(solid).",
         "const b = dn.box([0, 0, 0], [40, 40, 20]);\nconst corner = dn.edges(b, {where: {\"x\": 0, \"y\": 0}}).map(e => e.index);\ndn.fillet(b, corner, 3);", false},
        {"chamfer", "operations", "dn.chamfer(solid, edges, distance)", "Edges of a solid bevelled flat (ChamferEdge).",
         "const b = dn.box([0, 0, 0], [40, 40, 20]);\ndn.chamfer(b, [0, 1], 2);", false},
        {"offsetSurface", "operations", "dn.offsetSurface(objects, distance, {solid, bothSides, deleteInput}), dn.thicken(objects, thickness)", "Surfaces copied along their normals; solid joins the two into a solid (thicken does that and drops the input).",
         "const s = dn.surface([[[0, 0, 0], [0, 50, 10]], [[50, 0, 10], [50, 50, 0]]]);\ndn.thicken(s, 2);", false},
        {"shell", "operations", "dn.shell(solid, openFaces, thickness)", "A solid hollowed to a wall thickness, the faces given left open.",
         "const b = dn.box([0, 0, 0], [40, 40, 20]);\nconst top = dn.faces(b, {where: {\"normal\": [0, 0, 1]}}).map(f => f.index);\ndn.shell(b, top, 2);", false},
        {"pushFace", "operations", "dn.pushFace(solid, faces, distance, {join})", "Faces of a solid pushed out (or in, negative), joining or carving the solids it reaches (join: true).",
         "const b = dn.box([0, 0, 0], [40, 40, 20]);\nconst top = dn.faces(b, {where: {\"normal\": [0, 0, 1]}})[0].index;\ndn.pushFace(b, top, 10);", false},
        // subd
        {"subdBox", "subd", "dn.subdBox(min, max, {xFaces, yFaces, zFaces})", "A SubD box with that many faces along each side.",
         "dn.subdBox([0, 0, 0], [40, 40, 40], {xFaces: 2, yFaces: 2, zFaces: 2});", false},
        {"toSubD", "subd", "dn.toSubD(objects, {sharp})", "Meshes, surfaces or polysurfaces turned into SubD (the input replaced).",
         "const m = dn.mesh([[0, 0, 0], [10, 0, 0], [10, 10, 0], [0, 10, 0]], [[0, 1, 2, 3]]);\ndn.toSubD(m);", false},
        {"extrudeSubD", "subd", "dn.extrudeSubD(subd, faces, distance)", "SubD faces (indices from dn.faces) pulled out along their normals.",
         "const s = dn.subdBox([0, 0, 0], [40, 40, 40]);\nconst top = dn.faces(s, {where: {\"normal\": [0, 0, 1]}}).map(f => f.index);\ndn.extrudeSubD(s, top, 20);", false},
        {"crease", "subd", "dn.crease(subd, edges)", "SubD edges made sharp creases.",
         "const s = dn.subdBox([0, 0, 0], [40, 40, 40]);\nconst e = dn.edges(s).slice(0, 4).map(x => x.index);\ndn.crease(s, e);", false},
        {"toNurbs", "subd", "dn.toNurbs(objects)", "SubD turned into NURBS polysurfaces (ToNURBS, the SubD replaced).",
         "const s = dn.subdBox([0, 0, 0], [40, 40, 40]);\ndn.toNurbs(s);", false},
        // transforms
        {"move", "transforms", "dn.move(objects, vector, {copy})", "Objects moved by a vector (copy: true moves copies).", "const b = dn.box([0, 0, 0], [10, 10, 10]);\ndn.move(b, [50, 0, 0]);", false},
        {"copy", "transforms", "dn.copy(objects, vector)", "Copies moved by a vector; returns the copies.", "const b = dn.box([0, 0, 0], [10, 10, 10]);\nreturn dn.copy(b, [0, 20, 0]).id;", false},
        {"rotate", "transforms", "dn.rotate(objects, degrees, {center, axis, copy})", "Turned round an axis (default +z) through a centre (default the origin).",
         "const b = dn.box([0, 0, 0], [40, 10, 10]);\ndn.rotate(b, 45, {center: [0, 0, 0]});", false},
        {"scale", "transforms", "dn.scale(objects, factor | [sx, sy, sz], {center, copy})", "Scaled about a centre (default the origin), the same in all directions or each its own.",
         "const s = dn.sphere([0, 0, 0], 10);\ndn.scale(s, [2, 1, 1]);", false},
        {"mirror", "transforms", "dn.mirror(objects, origin, normal, {copy})", "Mirrored across the plane through origin square to normal.",
         "const b = dn.box([10, 0, 0], [20, 10, 10]);\ndn.mirror(b, [0, 0, 0], [1, 0, 0], {copy: true});", false},
        {"array", "transforms", "dn.array(objects, count, step, {count2, step2, count3, step3})", "Copies in a row (count along step), a grid or a block; returns only the copies (the originals stay first).",
         "const c = dn.cylinder([0, 0, 0], 2, 30);\ndn.array(c, 5, [20, 0, 0], {count2: 3, step2: [0, 20, 0]});", false},
        {"arrayPolar", "transforms", "dn.arrayPolar(objects, count, {center, axis, angle})", "Copies round an axis: count in all over angle degrees (360: evenly round).",
         "const b = dn.box([40, -2, 0], [50, 2, 5]);\ndn.arrayPolar(b, 8, {center: [0, 0, 0]});", false},
        {"transform", "transforms", "dn.transform(objects, matrix16, {copy}), dn.matrix.translation/rotation/scaling/mirroring/times", "Any 4 x 4 transform (16 numbers, row by row); dn.matrix builds and multiplies them.",
         "const b = dn.box([0, 0, 0], [10, 10, 10]);\nconst m = dn.matrix.times(dn.matrix.translation([0, 0, 50]), dn.matrix.rotation(30, [0, 0, 1], [5, 5, 0]));\ndn.transform(b, m);", false},
        {"remove", "transforms", "dn.remove(objects)", "Objects deleted.", "const b = dn.box([0, 0, 0], [10, 10, 10]);\ndn.remove(b);", false},
        // reading
        {"get", "reading", "dn.get(id)", "One object's details: kind (openNURBS's class: Brep, LineCurve, NurbsCurve ...), family (point, points, curve, surface, polysurface, mesh, subd, annotation, sdf, cage, block, other; a polysurface with closed true is a solid), name, layer, min, max, size, closed, valid, volume / area / length, faces, edges ...",
         "const b = dn.box([0, 0, 0], [10, 20, 30]);\nconst o = dn.get(b);\nreturn [o.kind, o.family, o.size, o.closed, o.volume];", false},
        {"objects", "reading", "dn.objects({name, layer, kind, tag}), dn.find(name), dn.selected()", "The model's objects as rows (id, kind, family, name, layer, min, max, size); filters take * and ? or a RegExp; kind matches the class or the family ({kind: 'curve'}).",
         "dn.name(dn.box([0, 0, 0], [5, 5, 5]), 'Post A');\nreturn [dn.objects({name: 'Post*'}).length, dn.find('Post A').size];", false},
        {"bbox", "reading", "dn.bbox(objects)", "The box round objects: {min, max, size, center}.", "const a = dn.sphere([0, 0, 0], 5), b = dn.sphere([20, 0, 0], 5);\nreturn dn.bbox([a, b]);", false},
        {"volume", "reading", "dn.volume(objects), dn.area(objects), dn.curveLength(curves)", "Summed volume of closed objects, area, or length of curves.",
         "const b = dn.box([0, 0, 0], [10, 10, 10]);\nreturn [dn.volume(b), dn.area(b), dn.curveLength(dn.line([0, 0, 0], [3, 4, 0]))];", false},
        {"faces", "reading", "dn.faces(id, {where}), dn.edges(id, {where}), dn.vertices(id, {where})", "A solid's (mesh's, SubD's) faces / edges as rows with index, type, point, normal ...; where picks by what they are ({\"normal\": [0, 0, 1]}, {\"z\": 10}, {\"type\": \"circle\", \"radius\": 5} ... as list_faces' where).",
         "const b = dn.box([0, 0, 0], [10, 10, 10]);\nreturn [dn.faces(b).length, dn.edges(b, {where: {\"z\": 10}}).length];", false},
        // evaluating (card 38A)
        {"divide", "evaluating", "dn.divide(curve, count), dn.divideLength(curve, length)",
         "A curve divided into equal lengths: count pieces (count + 1 points; count on a closed curve), or pieces `length` long from its start (the last one shorter). Each point {point, tangent, t, length}; point is a plain [x, y, z] that any dn function takes.",
         "const c = dn.arc([0, 0, 0], 50, 0, 180);\nconst pts = dn.divide(c, 6).map(e => e.point);\ndn.points(pts);\nreturn [pts.length, dn.divideLength(c, 40).length];", false},
        {"random", "evaluating", "dn.random(seed) -> r: r(), r.range(a, b), r.int(a, b), r.pick(list), r.shuffle(list), r.point(min, max)",
         "Random numbers that repeat for the same seed (Math.random gives new ones every run, so a script made with it builds something else each time): r() in [0, 1), r.int includes both ends.",
         "const r = dn.random(7);\nfor (let i = 0; i < 5; i++) dn.sphere(r.point([0, 0, 0], [100, 100, 0]), r.range(2, 6));\nreturn [r.int(1, 6), r.pick(['a', 'b', 'c'])];", false},
        {"curveAt", "evaluating", "dn.curveAt(curve, t, {normalized}), dn.curveDomain(curve), dn.pointAtLength(curve, length), dn.lengthAt(curve, t)",
         "A curve read at parameter t (normalized: t from 0 to 1 over its domain): {point, tangent, t}; its domain [t0, t1]; the point at an arc length from its start; the length from its start to t.",
         "const c = dn.line([0, 0, 0], [100, 0, 0]);\nreturn [dn.curveAt(c, 0.25, {normalized: true}).point, dn.pointAtLength(c, 40).point, dn.lengthAt(c, dn.curveDomain(c)[1])];", false},
        {"surfaceAt", "evaluating", "dn.surfaceAt(surface, u, v, {normalized, face}), dn.surfaceDomain(surface, {face})",
         "A surface (or a polysurface's face, 0 unless given) read at (u, v): {point, normal, du, dv, u, v}; normalized: u and v from 0 to 1. Its domain {u: [u0, u1], v: [v0, v1]}.",
         "const s = dn.surface([[[0, 0, 0], [0, 10, 0]], [[10, 0, 0], [10, 10, 5]]], {degreeU: 1, degreeV: 1});\nconst e = dn.surfaceAt(s, 0.5, 0.5, {normalized: true});\nreturn [e.point, e.normal, dn.surfaceDomain(s)];", false},
        {"closestPoint", "evaluating", "dn.closestPoint(object, point)",
         "The point on a curve {point, t, distance}, a surface or polysurface {point, u, v, normal, face, distance} or a mesh {point, distance} closest to a point.",
         "const s = dn.surface([[[0, 0, 0], [0, 10, 0]], [[10, 0, 0], [10, 10, 0]]], {degreeU: 1, degreeV: 1});\nconst c = dn.closestPoint(s, [3, 4, 7]);\nreturn [c.point, c.u, c.v, c.distance];", false},
        {"section", "evaluating", "dn.section(object, {x: n} | {y: n} | {z: n} | {origin, normal})",
         "Where a plane cuts an object (its display mesh: a mesh, SubD, surface or polysurface), read only: a list of loops {points, closed, length, min, max} (card CODEGEN2: a generator reads a reference mesh's stations so).",
         "const b = dn.box([0, 0, 0], [10, 20, 30]);\nconst s = dn.section(b, {z: 15});\nreturn [s.length, s[0].closed, s[0].max[1] - s[0].min[1]];", false},
        {"isocurve", "evaluating", "dn.isocurve(surface, 'u' | 'v', t, {normalized, face})",
         "The curve across a surface at one parameter ('u': along u at v = t; 'v': along v at u = t), added to the model.",
         "const s = dn.surface([[[0, 0, 0], [0, 10, 0]], [[10, 0, 0], [10, 10, 5]]], {degreeU: 1, degreeV: 1});\nconst c = dn.isocurve(s, 'u', 0.5, {normalized: true});\nreturn dn.curveLength(c);", false},
        // organising
        {"name", "organising", "dn.name(objects, name)", "Objects named.", "dn.name(dn.box([0, 0, 0], [5, 5, 5]), 'Plinth');", false},
        {"layer", "organising", "dn.layer(name, {color, current, visible, locked}), dn.setLayer(objects, name)", "A layer by name ('Parent::Child' a sublayer), made when missing; objects put on a layer (made when missing).",
         "dn.layer('Structure::Columns', {color: [200, 80, 40]});\nconst c = dn.cylinder([0, 0, 0], 3, 30);\ndn.setLayer(c, 'Structure::Columns');", false},
        {"color", "organising", "dn.color(objects, [r, g, b]), dn.hide, dn.show, dn.lock, dn.unlock, dn.tag(objects, tags)", "An object's own colour, visibility, lock and tags.",
         "const b = dn.box([0, 0, 0], [5, 5, 5]);\ndn.color(b, [255, 0, 0]);\ndn.tag(b, ['facade']);", false},
        {"delete", "organising", "dn.delete(objects)", "Objects deleted (ids, objects or a list of them), as Delete; returns what was removed.",
         "const a = dn.box([0, 0, 0], [5, 5, 5]);\nconst b = dn.box([10, 0, 0], [15, 5, 5]);\ndn.delete([a, b]);", false},
        {"group", "organising", "dn.group(objects, name)", "Objects grouped (two or more).", "const a = dn.box([0, 0, 0], [5, 5, 5]), b = dn.box([10, 0, 0], [15, 5, 5]);\ndn.group([a, b], 'Pair');", false},
        // calls
        {"command", "calls", "dn.command(line, ...inputs)", "Any Sophicfire command line, as run_command takes it, then the inputs a waiting command asks for: \"Enter\", a word or number, a point [x, y, z], {object: id}, {edge: [id, i]}, {face: [id, i]}, {select: ids}. Returns what it made, changed and removed; a command left waiting is cancelled and is an error.",
         "dn.command('Box 0,0,0 10,10,0 5');\nconst c = dn.circle([0, 0, 20], 5);\ndn.select(c);\ndn.command('ExtrudeCrv Solid=Yes 12');\nconst s = dn.command('Sphere 0,0,40 3');\nreturn s.id;", false},
        {"select", "calls", "dn.select(objects)", "Only these selected (for a command that works on the selection); dn.select([]) selects nothing.",
         "const b = dn.box([0, 0, 0], [5, 5, 5]);\ndn.select(b);\ndn.command('Move 0,0,0 0,0,10');", false},
        {"intent", "calls", "dn.intent({op, ...})", "One of Sophicfire's intents (describe_tool intent lists the ops); returns what it made with its answer as text.",
         "const b = dn.box([0, 0, 0], [40, 40, 20]);\nconst f = dn.faces(b, {where: {\"normal\": [0, 0, 1]}})[0].index;\ndn.intent({op: 'hole', on: {id: b.id, face: f}, diameter: 6, through: true});", true},
        {"tracery", "calls", "dn.tracery.set(name, text | {example}), .get(name), .line(name, line), .root(name, root, value), .remove(name, what), .delete(name), .list(), .ops(), .svg(name); motifs: .motifs(), .motif(spec), .design(spec, name)",
         "Construction step graphs (docs/commands/tracery.md): roots, compass-and-straightedge steps with branch rules (near:X, left:L, out:F ...), products (arcs on circles between named points, offsets, arrays) made as exact arcs. get answers every step's status (ok / failed / blocked), value and choice; a failed step keeps its last valid value and its curves stay. Each change is applied at once. Card 47C: motifs() lists frames, motifs, examples and the spec's fields; motif(spec) expands a motif into its steps without adding it (text, every step, the bars' openings); design(spec, name) adds a design as the Tracery command does (graph, construction and centre lines, trimmed bars; spec = {example, frame, motif, count, size, bar, layers, cusps, depth, levels, hub, at: [x, y, z]}); root() on a design's graph remakes its bars at once.",
         "dn.tracery.set('Rose', {example: 'trefoil'});\ndn.tracery.root('Rose', 'R', 120);\nconst g = dn.tracery.get('Rose');\nreturn [g.ok, g.items.find(i => i.name === 'F').value, g.objects.length];", false},
        {"tracery_drag", "calls",
         "dn.tracery.handles(name, key), .drag(name, key, handle, [x, y], {release, snap, snapRadius}), .value(name, key, handle, v), .hold(name, arc, hold), .release(name, circle, object), .chain(name, {prefix, start, angle, ends}), .explode(name)",
         "What dragging a tracery arc or circle does (docs/commands/tracery.md section 13), without a mouse. handles lists a curve's grips (id, role, where, what each sets, why one cannot move, a derived circle's freedom and what it touches) and the arc's hold; drag moves one grip to a point in the graph's plane (one undo step; an end dropped near a meeting or touching point becomes a meet / touch step; release lets go of one relation of a derived circle); value types a grip's quantity (radius, rise, angle, [x, y]); hold switches what an arc keeps while an end moves (centre, points, rise, radius, tangent) without moving it; release lets go of a relation for good; chain adds a tangent arc chain (G1); explode turns the graph's curves into plain NURBS, one way.",
         "dn.tracery.set('Rose', {example: 'trefoil'});\nconst h = dn.tracery.handles('Rose', 'foil#1');\nconst rim = h.handles.find(x => x.id === 'radius:Outer');\ndn.tracery.drag('Rose', 'foil#1', 'radius:Outer', [rim.at[0] * 1.2, rim.at[1] * 1.2]);\ndn.tracery.chain('Rose', {prefix: 'c', start: [-150, 0], angle: 90, ends: [[-120, 60], [-60, 80]]});\ndn.tracery.hold('Rose', 'c1', 'rise');\nreturn dn.tracery.get('Rose').items.find(i => i.name === 'R').line;", false},
        {"tracery_pattern", "calls",
         "dn.tracery.field(spec, name), .cut(name, {mode, boundary, frame, fadeFrom, fadeDistance, fadePoint, fadeMin}), .map(name, {mode, surface, face, periods, rims, swap, flip}), .pattern(name), .patterns(), .setPattern(name, spec), .deletePattern(name)",
         "Card 47D (docs/commands/tracery.md section 15): a field of copies of a tracery cell (a design's or graph's name: cell), by symmetry 'rotation' (count n, mirror, rings, centre, spacing), 'wallpaper' (group p1 p2 pm pg pmm p4 p4m p3 p6 p6m, nx, ny, dx, dy), 'roll' (a strip of count copies rolled into a ring by the log-polar map; inner) or 'unroll' (rotation rings unrolled into a strip; inner, outer); also bar, layers, depth, angle, at: [x, y, z]. cut: by a closed curve's id, mode 'cut' (cut off), 'frame' (a bar along it, all one piece), 'whole' (whole cells only) or 'fade' (bars narrowing towards the boundary, or towards fadePoint), 'none'. map: 'fit' (over the whole surface) or 'ring' (round a closed surface, periods copies round, the seam closing), 'none'. Each is one undo step and answers {pattern: {name, copies, openings, pieces, keptCells, periods, seamGap, exact, objects}}; the pattern follows its cell, boundary and surface when they change.",
         "dn.tracery.design({example: 'panel'}, 'Cell');\nconst p = dn.tracery.field({cell: 'Cell', symmetry: 'wallpaper', group: 'p1', nx: 3, ny: 2}, 'Panel');\nconst c = dn.circle([100, 50, 0], 160);\nconst k = dn.tracery.cut('Panel', {mode: 'frame', boundary: c.id});\nreturn [p.pattern.copies, k.pattern.pieces, k.pattern.openings];", false},
        {"tracery_solid", "calls",
         "dn.tracery.solid({source, method, height, steps, stepWidth, stepOuter, inward, section, path, sectionWidth, profile, blend, resolution, output} | {example, at}, name), .solids(), .deleteSolid(name), .check(name, {use, minWire, minHole, metal, minRib, tool}), .cutlines(name, {format, path})",
         "Card 47E (docs/commands/tracery.md section 16): a design's or pattern's bars grown into a solid, like TracerySolid. method 'steps' (rings offset by stepWidth each, every one standing higher: exact arcs and lines; a ring band bent round its surface, height its thickness, inward against the normal), 'sweep' (section 'flat', 'bevel', 'round', 'torus', 'groove', 'ridge' or 'moulding:cornice' ...; path 'outline' (card 47G, the default: the section carved round every opening's outline and the outer edge, reaching sectionWidth in, mitred at corners, the top flat: one exact polysurface, no Booleans; stepOuter false keeps the outer edge straight) or 'centre' (47E: swept along each centre line, mitred at outside corners, joined by a Boolean union)) or 'sdf' (profile 'dome', 'round' or 'ridge' from the distance to each centre line with its own half width, junctions blended by blend; output 'sdf' an SDF object, 'mesh', 'nurbs'). Examples 'ring', 'pendant', 'panel'. One undo step; the solid is made again when its source changes. check gives the manufacturing numbers of a solid (its source's plane outlines and its volume), a design or a pattern: use 'jewellery' (minWire, minHole, sharpCusps, pieces, volume, weight in metal: silver, gold18, gold14, gold22, gold24, platinum, palladium, brass, bronze, titanium, steel, wax) or 'panel' (minWire is the narrowest rib, minHole the smallest cut gap, tightCorners, openRatio, cutLength), with summary and problems in words; lengths in model units (unitsPerMm). cutlines gives the outlines as 'svg' or 'dxf' text (exact arcs and lines), written to path when given.",
         "const s = dn.tracery.solid({example: 'pendant', at: [0, 0, 0]});\nconst c = dn.tracery.check(s.solid.name, {use: 'jewellery', metal: 'silver'});\nconst svg = dn.tracery.cutlines(s.solid.name, {format: 'svg'});\nreturn [s.solid.closed, c.pieces, c.weight > 0, svg.text.length > 100];", false},
        {"tracery_ai", "calls", "dn.tracery.plate(name, {stage, letters, legend, width, panels, frames, path}), .spec(name), .setSpec(name, {roots, lines, design, pattern | field | cut | map, solid}), .relations(name, {tol, id})",
         "Card 47F (docs/commands/tracery.md section 17). plate: the construction drawn as a plate (dashed red construction, only the used parts of big circles, centres + struck / * found by tangency, radius arrows to the points of contact, points lettered A, B ... and new centres a, b ...) beside the finished tracery; answers {svg, stages: [{index, kind (given, step, product, bars, pattern, solid), name, label, line, note}], letters: {A: 'Top', ...}, count}; stage: n draws the replay at that stage, frames: true every stage's svg, path writes .svg. spec: a graph's, design's, pattern's or solid's whole chain (graph roots and text, design values, pattern field / cut / map, solid method; downstream patterns and solids). setSpec: change fields by stage in one undo step; answers {changed, recomputed: the stages made again, kept: those left alone}: a solid's height recomputes only the solid, a root of the cell recomputes graph, design, pattern and solid. relations: whether every touch / tangent step touches (error), the symmetry of the centre lines (order, mirrors, against the claimed array count) and whether the bars keep their width; holds and a summary.",
         "dn.tracery.design({example: 'circles6'}, 'Six');\nconst p = dn.tracery.plate('Six', {stage: 3});\nconst r = dn.tracery.relations('Six');\nconst c = dn.tracery.setSpec('Six', {design: {bar: 5}});\nreturn [p.count > 5, p.svg.length > 1000, r.holds, r.symmetry.order, c.spec.recomputed.indexOf('design:Six') >= 0];", false},
        {"tracery_rules", "calls", "dn.tracery.arch(name, {type, span, rise, ratio, lower, depth, at, angle}), .volute(name, {turns, ratio, radius, eye, hand, at}), .moulding(name, {profile, stack, module, at})",
         "Card 48A (docs/commands/arches_mouldings.md): an arch (semicircular, equilateral, lancet, drop, segmental, three-centred, five-centred, ogee, tudor), an Ionic volute or a moulding section (cornice, base, ovolo, cavetto, cyma_recta, cyma_reversa, bevel, fillet, band, torus, scotia, or a stack 'kind:height:step,...' in modules) made as a construction step graph, like the Arch, Volute and Moulding commands: span and rise exact, arcs tangent where the type says, the section one closed curve (product 'section', an arch ring 'ring' with depth). Change it with the other dn.tracery calls (root 'h' is an arch's rise, 's' its span, 'm' a moulding's module).",
         "dn.tracery.arch('Door', {type: 'ogee', span: 100, rise: 80});\ndn.tracery.root('Door', 'h', 90);\ndn.tracery.volute('Scroll', {turns: 3, radius: 80, eye: 10, at: [300, 0]});\nconst m = dn.tracery.moulding('Crown', {profile: 'cornice', module: 10, at: [0, -200]});\nconst g = dn.tracery.get('Door');\nreturn [g.ok, g.products.length, dn.tracery.get('Crown').products.find(p => p.name === 'section').status];", false},
        {"arch", "calls", "dn.arch.levels/walls/room/door/window/windows/slab/stair/roof/set/move/delete/name_many/layout({...})", "Architecture objects: the intent op of that name (dn.arch.walls(a) is dn.intent({op: 'walls', ...a})).",
         "dn.arch.levels({count: 2, storey_height: 3000});\ndn.arch.walls({corners: [[0, 0], [8000, 5000]], thickness: 200});", true},
        {"proportions", "calls",
         "dn.proportions.systems(), .system(name), .analyze({rects | text | objects + view | building: {style}, systems, style, tolerance, trials, grade, draw, svg}), .generate({system, width, height, at, view, levels, grade, ratio, svg}), .example('gothic' | 'classical', {svg})",
         "Proportion systems as data (golden, root2, root3, whole, ad-quadratum, ad-triangulum, regulating-lines, figure-series, cai-fen, tatami; docs/commands/proportions.md). analyze reads a layout (rectangles kind:outline/bay/storey/opening/part in a plane, model units; or objects seen from a view; or a building generated in a style) and answers the relations found (shape, equal, ratio, row, diagonal, parallel, perpendicular, series, module, rule) with their errors, and the baseline: how many relations random layouts of the same parts find (found against random_mean and random_p90, and a verdict), so a relation is read only when it is beyond chance. tolerance is in percent (1). draw: true puts the best relations as red lines on Proportions::Analysis. generate draws a system's control lines on a frame as a construction step graph (TraceryGraph and dn.tracery edit it). svg: true adds the drawing in the diagram grammar.",
         "const a = dn.proportions.analyze({rects: [{kind: 'outline', x0: 0, y0: 0, x1: 16180, y1: 10000}, {kind: 'opening', x0: 2000, y0: 2000, x1: 4000, y1: 4828}], trials: 50});\nconst g = dn.proportions.generate({system: 'ad-quadratum', width: 30000, view: 'front'});\nreturn [a.relations.length, a.baseline.random_mean, g.graph, g.objects.length];", false},
        {"dynamic_symmetry", "calls",
         "dn.proportions.armatures(), .dynamic({root, armature, width, height, portrait, increment, mad, n, eye, crop, pick, show, all, svg}), .armature({...the same, view, at}), .compose({root, armature, at, width, height, eye}), .analyze({rects ..., armature: 'all' | names, root})",
         "Card 48D (docs/commands/proportions.md section 10): a root rectangle (phi, rootphi, root2 ... root9, 3:2, 5:4, 4:3, square, or a ratio) and one of ten armatures (basic, mad, stacked, rebated, overlapping, overlapping_mad, theme, reciprocals, whirling, side_by_side), every line, crossing and sub-rectangle named (LL_UR, LL_top_1_4, recip_UL, eye_UR, centre, rebate_R, square_R, rest_L.eye_UR, wcut2, warc3, x_A__B or A&B). dynamic answers the named elements (read only): lines, arcs, points with u, v (fractions from the lower left) and where in words, rects, picked. pick takes names, globs (LL_top_*), groups (diagonals, reciprocals, fans, rebates, squares, whirl, spiral, eyes, crossings, rects), corner:LL, side:left, rect:square_R, and -name to leave out; crop (left, right, top, bottom, lower-left ..., or x0,y0,x1,y1 fractions) keeps a part. armature puts it into the model as an exact construction step graph (picked red, the rest faint; TraceryGraph set r or W recomputes everything). compose gives where a named point lies in a picture of a size (pixels), for framing a screenshot (MCP set_camera compose=). analyze with armature reads which lines and points a layout uses, against random layouts of the same parts.",
         "const d = dn.proportions.dynamic({root: 'phi', armature: 'whirling', n: 6, pick: 'spiral,eye_UR'});\nconst e = d.points.find(p => p.name === 'eye_UR');\nconst g = dn.proportions.armature({root: 'root5', armature: 'rebated', width: 22360, pick: 'square_R,rest_L.eye_UR', view: 'front'});\nconst c = dn.proportions.compose({root: 'phi', at: 'eye_UR', width: 1600, height: 900});\nreturn [d.picked.length, e.u.toFixed(3), g.graph, c.pixel.map(Math.round)];", false},
        {"grammar", "calls",
         "dn.grammar.grammars(), .grammar(id), .ops(), .check(json), .derive(grammar, {params, seed, steps, svg}), .start(grammar, {name, params, seed, at, bar, frame, depth, steps}), .step(name, {rule, shape, count}), .run(name, count), .undo(name, count), .rule(name, ruleJson), .set(name, {params, seed, bar, frame, depth}), .get(name), .list(), .replay(name), .svg(name), .remove(name)",
         "Shape grammars (docs/commands/grammar.md): labelled shapes (polygons, circles, gaps between three touching circles) rewritten by rules, one application at a time, deterministic with a seed. A grammar is JSON (data/grammars/schema.json): params, an axiom, rules (label, kind, when conditions over area/width/length/depth/sides/u, op crack|obb_split|divide|fill|relabel, params, out labels, weight, priority), order (largest|oldest|newest), output (bars, frame). The library: ice-ray (ice-ray lattice, cracks by angle and area rules), tangent-fill (47C's fill), lot-split (45B's lots), tripartite. derive tries one without the document; start puts a derivation in the document (lines on Grammar::Lines, the trimmed bars on Grammar::Bars); step/run/undo change it (one undo step each), the derivation list (rule, shape, chosen) replays exactly. Lengths in model units. grammar may be an id or a grammar object written by you.",
         "const d = dn.grammar.derive('ice-ray', {params: {W: 400, H: 600}, seed: 3});\nconst g = dn.grammar.start('tripartite', {name: 'Plan'});\ndn.grammar.step('Plan');\ndn.grammar.step('Plan', {rule: 'hall'});\nconst back = dn.grammar.undo('Plan');\nreturn [d.shapes.length, d.steps, dn.grammar.get('Plan').derivation.length, dn.grammar.replay('Plan').ok];", false},
        {"style", "calls", "dn.style(name or {style}, {mix}), dn.styles(words, {period, region, architect})",
         "An architectural style as an object (every layer, lengths in metres; mix: 'classical 0.7, modernist 0.3'), or the styles matching words as text (describe_style, find_styles).",
         "const s = dn.style('classical');\nreturn [s.proportion.bay, s.composition.cornice, dn.styles('pilotis')];", true},
        {"nodes", "calls", "dn.nodes({op, ...})", "The node editor's graph, as the nodes tool takes it (op=template, build, set, bake ...).",
         "const r = dn.nodes({op: 'template', name: 'twisting_tower', params: {floors: 6}, bake: true});\nreturn r.made.length;", true},
        {"check", "calls", "dn.check({ids, checks, expect ...})", "The check tool's checks with pass / fail and numbers, as an object.",
         "const b = dn.box([0, 0, 0], [10, 10, 10]);\nconst r = dn.check({ids: [b.id], checks: ['closed', 'volume']});\nreturn r.pass;", true},
        {"tool", "calls", "dn.tool(name, args)", "Another Sophicfire tool that works on the model: find_objects, relations, list_features, read_building, name_object, set_history_value, describe_command ...",
         "dn.box([0, 0, 0], [10, 10, 10]);\nreturn dn.tool('describe_command', {name: 'Box'}).text.length > 0;", true},
        {"render", "calls", "dn.render.open(scene), .scene(code), .material(objs, name, {...}), .environment(path, {...}), .camera({follow, view}), .play(mode), .close(), .call({op, ...})",
         "The render window (the model drawn by three.js with lights, materials, textures, shadows, post-processing, controls: what the script engine's "
         "THREE leaves out) asked from a script. The calls are kept and done by the window, in order, after the script has ended and its "
         "changes are kept (so the window shows what the script made); the answer of the run then says what the window said (a scene's "
         "errors with line numbers, the frame rate). scene / open take Studio, Daylight, Waterfront or Night, or a scene's code (an ES module: "
         "import * as THREE from 'three'; export default function setup(sf) {...}; get_guide topic=render_window); material takes objects "
         "(or 'selected') and a ready material's name ('copper', 'automatic') or {texture: path, tile: [w, h]}. A dry run leaves the window "
         "alone. call takes the render_window tool's own arguments (op open, set_scene, material, environment, camera, play, close). Pictures, videos and status are the render_window tool's, after the script. Not in script nodes or code generators.",
         "const b = dn.box([0, 0, 0], [4000, 3000, 2800]);\ndn.render.open('Daylight');\ndn.render.material(b, 'concrete');", true},
        {"print", "calls", "print(...), console.log(...)", "Text for the answer (values as JSON).", "print('hello', {a: 1}, [1, 2]);", false},
        // Card THREE-JS (docs/commands/three_js_scripts.md)
        {"addThree", "three.js", "dn.addThree(object, {as, yUp, scale, name, layer, color, group, quads})",
         "JavaScript only. three.js objects into the model: a Mesh, a Group / Scene / Object3D (every visible Mesh below it, world matrix "
         "applied) or a BufferGeometry. as: 'auto' (the default) makes NURBS where the geometry has an exact form or is rebuilt within the "
         "model's tolerance the way it is generated (a torus knot: a circle swept along its curve; a ParametricGeometry: a surface through "
         "its function's points; parts[i].rebuilt and .deviation say so) and one mesh object per other Mesh; 'nurbs' also the approximated "
         "ones; 'rebuild' also remakes from its triangles what would stay a mesh (quads: how many quads QuadRemesh is asked for); 'mesh' "
         "makes meshes with three.js's normals. The global THREE "
         "(three.js r187's geometry, maths, curves and shapes; no renderer, textures or DOM) loads when a script first reads it. "
         "yUp (default true) turns three.js's Y-up into the model's Z-up ((x, y, z) -> (x, -z, y)); one three.js unit is one model "
         "unit times scale (default 1). color [r, g, b], 0xrrggbb, '#rrggbb' or a THREE.Color (else the material's). Returns "
         "{id, ids, made, triangles, dropped (triangles with no area), skipped (lines, points, hidden)}. describe_script_api "
         "name=three: what THREE has, the syntax the engine takes, examples.",
         "const knot = new THREE.Mesh(new THREE.TorusKnotGeometry(40, 12, 120, 16), new THREE.MeshStandardMaterial({ color: 0x2f7fd0 }));\n"
         "knot.position.y = 60;  // three.js's up is the model's Z\n"
         "const r = dn.addThree(knot, { name: 'Knot' });\nreturn [r.id, r.parts[0].kind, r.parts[0].deviation];", false},
        // Roadmap item 10.
        {"rebuildMesh", "three.js", "dn.rebuildMesh(meshes, {quads, as, keep, fit, hardEdges, check})",
         "A mesh already in the model with no way of generating it left to follow (a scan, a sculpt, an imported or hand-edited mesh) made "
         "again as NURBS from its triangles: QuadRemesh into quads (quads: how many; default a quarter of the triangles, 200 to 2000), a SubD "
         "of those fitted back onto the mesh (fit: false leaves the SubD as QuadRemesh gave it), the SubD's NURBS (as: 'subd' stops at the "
         "SubD). The mesh is replaced (keep: true leaves it). Returns {id, ids, made, removed, deviation, parts [{from, ids, as, quads, "
         "deviation, checked}]}: deviation is the farthest that `checked` of the mesh's vertices (check: at most how many, default 2000) lie "
         "from the result, in model units. An approximation of a smooth form: more quads come nearer and take longer (seconds); a form that "
         "has a way of generating it (a revolve, a sweep, a surface through points) is better made that way.",
         "const m = dn.addThree(new THREE.Mesh(new THREE.IcosahedronGeometry(20, 4)), { as: 'mesh' });\n"
         "const r = dn.rebuildMesh(m.id, { quads: 200 });\nreturn [r.id, r.deviation];", false},
        // Card THREE-JS2 (docs/commands/three_js_scripts_2.md).
        {"three.nurbs", "three.js", "dn.addThree(object or curve, {as: 'auto' | 'nurbs' | 'mesh', ...})",
         "JavaScript only. The default as: 'auto' makes three.js's geometries from their parameters as NURBS: Box, RoundedBox (add-on, edges "
         "filleted), Sphere, Cylinder, Cone, Torus (revolved, partial ones too), Circle, Ring, Plane, Shape (planar, holes kept), "
         "Lathe (revolved; userData.profile = curve for a smooth one), Extrude / Text (caps and sides, holes, bevel as chamfer or "
         "fillet, extrudePath as a sweep), Tube (a pipe); the matrix (also non-uniform scale) followed exactly; others stay meshes "
         "(said in meshed). 'auto' (the default): NURBS only where exact; 'nurbs' also the approximated ones; 'mesh': meshes. A curve (Line, Bezier, Ellipse / Arc, CatmullRomCurve3, SplineCurve, "
         "Path, Shape, ShapePath, NURBSCurve) gives curve objects, exactly; a NURBSSurface a surface. Returns also parts [{name, "
         "geometry, as, kind, ids, exact, note}] and meshed. describe_script_api name=three: the whole list.",
         "const s = new THREE.Shape();\ns.moveTo(0, 0); s.lineTo(60, 0); s.lineTo(60, 40); s.lineTo(0, 40); s.closePath();\n"
         "const h = new THREE.Path(); h.absarc(30, 20, 10, 0, Math.PI * 2, true); s.holes.push(h);\n"
         "const g = new THREE.ExtrudeGeometry(s, { depth: 10, bevelEnabled: false });\n"
         "const r = dn.addThree(g, { as: 'nurbs', yUp: false, name: 'Plate' });\n"
         "return [r.parts[0].kind, r.parts[0].exact, dn.volume(r.id)];", false},
        {"three.addon", "three.js", "dn.three.addon(name), dn.three.addons()",
         "JavaScript only. One of three.js's add-ons (examples/jsm) loaded and its exports returned (once per run): loaders "
         "(SVGLoader, OBJLoader, STLLoader, PLYLoader, PCDLoader, XYZLoader, VOXLoader, GCodeLoader, FontLoader ...), geometries "
         "(RoundedBoxGeometry, TextGeometry, ParametricGeometry, ConvexGeometry, TeapotGeometry ...), curves (NURBSCurve, "
         "NURBSSurface, CurveExtras), maths (ConvexHull, SimplexNoise, ImprovedNoise ...), modifiers and utils. The folder may "
         "be left out. dn.three.addons(): the list, each with what it does. Add-ons needing WebGL, a page, workers, WebAssembly "
         "or the network are not offered.",
         "const { RoundedBoxGeometry } = dn.three.addon('geometries/RoundedBoxGeometry');\n"
         "const r = dn.addThree(new THREE.Mesh(new RoundedBoxGeometry(40, 20, 30, 4, 5)), { as: 'nurbs', name: 'Soap' });\n"
         "return [dn.three.addons().length, r.parts[0].kind];", false},
        {"three.font", "three.js", "dn.three.font(family, {weight, italic}) (also dn.threeFont)",
         "JavaScript only. A three.js Font made from a font installed on this computer (Helvetica when family is ''), for "
         "TextGeometry (add-on) or font.generateShapes(text, size); glyphs with their holes, read as a text uses them.",
         "const { TextGeometry } = dn.three.addon('TextGeometry');\n"
         "const g = new TextGeometry('AB', { font: dn.three.font('Helvetica'), size: 20, depth: 4 });\n"
         "return dn.addThree(new THREE.Mesh(g), { as: 'nurbs', yUp: false }).made.length;", false},
        {"readText", "three.js", "dn.readText(path), dn.readBytes(path)",
         "JavaScript only. One file read, its whole path (/... or ~/...), at most 50 MB: as text, or as an ArrayBuffer (for "
         "three.js's loaders). Only with Full permission (Tools > MCP Permissions) or in the user's own Script Editor; refused "
         "at Modeling permission, in script nodes and in code generators (nothing is read).",
         "// Refused unless the run may read files:\nlet said = '';\ntry { dn.readText('~/logo.svg'); } catch (e) { said = e.message; }\nreturn said;", false},
    };
    return list;
}

namespace {
QString entryText(const ApiFunction& f, bool full)
{
    QString t = QStringLiteral("%1\n    %2").arg(QString::fromUtf8(f.signature), QString::fromUtf8(f.summary));
    if (full) {
        t += QStringLiteral("\n  Example (runs as it is in run_code%1):\n").arg(f.window ? QString() : QString());
        for (const QString& l : QString::fromUtf8(f.example).split(QLatin1Char('\n'))) t += QStringLiteral("    ") + l + QLatin1Char('\n');
    }
    return t;
}
}  // namespace

QString describeScriptApi(const QString& nameIn, const QString& query)
{
    const auto& all = apiFunctions();
    QString name = nameIn.trimmed();
    if (name.startsWith(QStringLiteral("dn."))) name = name.mid(3);
    if (!name.isEmpty()) {
        for (const ApiFunction& f : all)
            if (name.compare(QString::fromUtf8(f.name), Qt::CaseInsensitive) == 0) return entryText(f, true);
        // A name listed beside another (sub, mul, arc3, cap ...): the entry whose form names it.
        const QRegularExpression word(QStringLiteral("(dn\\.|\\b)%1\\(").arg(QRegularExpression::escape(name)), QRegularExpression::CaseInsensitiveOption);
        for (const ApiFunction& f : all)
            if (word.match(QString::fromUtf8(f.signature)).hasMatch()) return entryText(f, true);
        return QStringLiteral("No function dn.%1. describe_script_api with query= searches by words; with nothing it lists every function.").arg(name);
    }
    if (!query.trimmed().isEmpty()) {
        const QStringList words = query.toLower().split(QRegularExpression(QStringLiteral("\\W+")), Qt::SkipEmptyParts);
        std::vector<std::pair<int, const ApiFunction*>> hits;
        for (const ApiFunction& f : all) {
            const QString hay = (QString::fromUtf8(f.name) + u' ' + QString::fromUtf8(f.group) + u' ' + QString::fromUtf8(f.signature) + u' ' +
                                 QString::fromUtf8(f.summary)).toLower();
            int score = 0;
            for (const QString& w : words)
                if (hay.contains(w)) score += QString::fromUtf8(f.name).toLower().contains(w) ? 3 : 1;
            if (score) hits.emplace_back(score, &f);
        }
        std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first > b.first; });
        if (hits.empty()) return QStringLiteral("No dn function matches \"%1\". describe_script_api with nothing lists every function.").arg(query);
        QStringList out{QStringLiteral("dn functions for \"%1\" (best first):").arg(query)};
        for (size_t i = 0; i < hits.size() && i < 6; ++i) out << entryText(*hits[i].second, i < 3);
        return out.join(QLatin1Char('\n'));
    }
    QStringList out{QStringLiteral(
        "run_code runs JavaScript in Sophicfire against the model, as ONE undo step (a script that throws is taken back whole). "
        "Everything goes through the global dn. Points are [x, y, z] lists. A function that changes the model returns "
        "{id, ids, made, changed, removed}: id is the new object (later calls take it, the result itself, or lists of them). "
        "return a value to see it in the answer; print() adds lines. params.NAME are the script's parameters. Model units "
        "(dn.units()). Points that dn gives back (curveAt, surfaceAt, closestPoint, divide ...) are plain lists any dn "
        "function takes. A script runs in one go: it cannot stop to ask for a click, a number or a pick (it runs inside a "
        "time limit, and when an AI runs it nobody may be at the screen): give choices as params, select objects before it "
        "runs (dn.selected()), or run a second script with what the first one answered. Random numbers: dn.random(seed), "
        "which repeats. describe_script_api name=box gives one function with an example; query=words searches.")};
    QString group;
    for (const ApiFunction& f : all) {
        if (group != QString::fromUtf8(f.group)) {
            group = QString::fromUtf8(f.group);
            out << QStringLiteral("\n## %1").arg(group);
        }
        out << QStringLiteral("- %1").arg(QString::fromUtf8(f.signature));
    }
    return out.join(QLatin1Char('\n'));
}

}  // namespace dn::code
