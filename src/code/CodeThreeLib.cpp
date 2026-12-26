// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-JS2 (docs/commands/three_js_scripts_2.md): the JavaScript half of three.js made as NURBS, its add-ons and
// fonts, evaluated once per engine the first time a script asks for one of them (dn.addThree with as 'nurbs' or 'auto',
// or a curve; dn.three.addon / font). Curves become NURBS numbers here, exactly: lines and Bezier curves as they are,
// ellipse arcs as rational quadratics (the same curve; its parameter runs differently), Catmull-Rom and spline curves as
// their cubic pieces joined (knots spaced as the pieces' own lengths, so smooth joins keep one knot of multiplicity 2),
// NURBSCurve / NURBSSurface with their own knots and weights. Geometries become specs from their `parameters`
// (code/CodeThreeNurbs.cpp makes them). The polyfills SVGLoader and the text-format loaders need (DOMParser for SVG
// only, TextDecoder, TextEncoder) are installed with the first add-on.
#include "code/CodeThree.h"

namespace dn::code {

const char* threeLibJs()
{
    return R"DNJS(
(function (global, H, U) {
'use strict';
var T = H.three();
function v3(p) { return [p.x, p.y, p.z === undefined ? 0 : p.z]; }
function sub(a, b) { return [a[0] - b[0], a[1] - b[1], a[2] - b[2]]; }
function addv(a, b) { return [a[0] + b[0], a[1] + b[1], a[2] + b[2]]; }
function mul(a, s) { return [a[0] * s, a[1] * s, a[2] * s]; }
function len(a) { return Math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// ---- curves as NURBS numbers ({k: 'nurbs', d, cv: [x, y, z, w ...], kn}), openNURBS's knots (points + degree - 1)
function nurbs(d, pts, kn) {
  var cv = [];
  pts.forEach(function (p) { cv.push(p[0], p[1], p[2], p.length > 3 ? p[3] : 1); });
  return { k: 'nurbs', d: d, cv: cv, kn: kn };
}
function bezier(pts) {
  var d = pts.length - 1, kn = [];
  for (var i = 0; i < d; i++) kn.push(0);
  for (i = 0; i < d; i++) kn.push(1);
  return nurbs(d, pts, kn);
}
// Cubic pieces [b0, b1, b2, b3] with parameter lengths `spans`: one curve; where two pieces meet smoothly (C1 in these
// spans) the joint knot is double and the joint point is left out (it follows from its neighbours), else triple.
function cubicPieces(pieces, spans) {
  var pts = [pieces[0][0]], kn = [0, 0, 0], u = 0;
  for (var k = 0; k < pieces.length; k++) {
    var b = pieces[k];
    pts.push(b[1], b[2]);
    u += spans[k];
    if (k < pieces.length - 1) {
      var n = pieces[k + 1], L = mul(sub(b[3], b[2]), 1 / spans[k]), Rr = mul(sub(n[1], n[0]), 1 / spans[k + 1]);
      if (len(sub(L, Rr)) <= 1e-9 * (len(L) + len(Rr)) + 1e-300) kn.push(u, u);
      else { pts.push(b[3]); kn.push(u, u, u); }
    } else {
      pts.push(b[3]); kn.push(u, u, u);
    }
  }
  return nurbs(3, pts, kn);
}
function ellipseSpec(c) {
  var twoPi = Math.PI * 2, delta = c.aEndAngle - c.aStartAngle, same = Math.abs(delta) < Number.EPSILON;
  while (delta < 0) delta += twoPi;
  while (delta > twoPi) delta -= twoPi;
  if (delta < Number.EPSILON) delta = same ? 0 : twoPi;
  if (c.aClockwise === true && !same) delta = delta === twoPi ? -twoPi : delta - twoPi;
  if (delta === 0) return null;
  var n = Math.max(1, Math.ceil(Math.abs(delta) / (Math.PI / 2) - 1e-9)), a = delta / n, w = Math.cos(a / 2);
  var cr = Math.cos(c.aRotation || 0), sr = Math.sin(c.aRotation || 0);
  function at(u, v) {
    var x = c.xRadius * u, y = c.yRadius * v;
    return [c.aX + x * cr - y * sr, c.aY + x * sr + y * cr, 0];
  }
  var pts = [], kn = [];
  for (var k = 0; k <= n; k++) {
    var t = c.aStartAngle + k * a;
    pts.push(at(Math.cos(t), Math.sin(t)).concat([1]));
    if (k < n) { var m = t + a / 2, p = at(Math.cos(m) / w, Math.sin(m) / w); p.push(w); pts.push(p); }
    kn.push(k, k);
  }
  return nurbs(2, pts, kn);
}
function catmullSpec(c) {
  var P = c.points.map(v3), l = P.length, closed = !!c.closed;
  if (l < 2) return null;
  var pieces = [], spans = [], segs = closed ? l : l - 1;
  for (var i = 0; i < segs; i++) {
    var p0 = closed || i > 0 ? P[(i - 1 + l) % l] : sub(mul(P[0], 2), P[1]);
    var p1 = P[i % l], p2 = P[(i + 1) % l];
    var p3 = closed || i + 2 < l ? P[(i + 2) % l] : sub(mul(P[l - 1], 2), P[l - 2]);
    var t1, t2, h = 1;
    if (c.curveType === 'centripetal' || c.curveType === 'chordal' || c.curveType === undefined) {
      var pw = c.curveType === 'chordal' ? 0.5 : 0.25;
      var sq = function (a, b) { var d = sub(a, b); return d[0] * d[0] + d[1] * d[1] + d[2] * d[2]; };
      var dt0 = Math.pow(sq(p0, p1), pw), dt1 = Math.pow(sq(p1, p2), pw), dt2 = Math.pow(sq(p2, p3), pw);
      if (dt1 < 1e-4) dt1 = 1;
      if (dt0 < 1e-4) dt0 = dt1;
      if (dt2 < 1e-4) dt2 = dt1;
      t1 = mul(addv(sub(mul(sub(p1, p0), 1 / dt0), mul(sub(p2, p0), 1 / (dt0 + dt1))), mul(sub(p2, p1), 1 / dt1)), dt1);
      t2 = mul(addv(sub(mul(sub(p2, p1), 1 / dt1), mul(sub(p3, p1), 1 / (dt1 + dt2))), mul(sub(p3, p2), 1 / dt2)), dt1);
      h = dt1;
    } else {
      var ten = c.tension === undefined ? 0.5 : c.tension;
      t1 = mul(sub(p2, p0), ten);
      t2 = mul(sub(p3, p1), ten);
    }
    pieces.push([p1, addv(p1, mul(t1, 1 / 3)), sub(p2, mul(t2, 1 / 3)), p2]);
    spans.push(h);
  }
  return cubicPieces(pieces, spans);
}
function splineSpec(c) {
  var P = c.points.map(v3), l = P.length;
  if (l < 2) return null;
  var pieces = [], spans = [];
  for (var i = 0; i < l - 1; i++) {
    var p0 = P[i === 0 ? i : i - 1], p1 = P[i], p2 = P[i > l - 2 ? l - 1 : i + 1], p3 = P[i > l - 3 ? l - 1 : i + 2];
    var a = mul(sub(p2, p0), 0.5), b = mul(sub(p3, p1), 0.5);
    pieces.push([p1, addv(p1, mul(a, 1 / 3)), sub(p2, mul(b, 1 / 3)), p2]);
    spans.push(1);
  }
  return cubicPieces(pieces, spans);
}
function isNurbsCurve(c) {
  return c && typeof c.degree === 'number' && Array.isArray(c.knots) && Array.isArray(c.controlPoints) && c.controlPoints.length > 0 &&
         typeof c.controlPoints[0].w === 'number' && !Array.isArray(c.controlPoints[0]);
}
function isNurbsSurface(s) {
  return s && typeof s.degree1 === 'number' && typeof s.degree2 === 'number' && Array.isArray(s.knots1) && Array.isArray(s.controlPoints);
}
function isCurve(c) { return !!c && typeof c === 'object' && (c.isCurve === true || typeof c.getPoint === 'function' && typeof c.getPoints === 'function' && !c.isObject3D); }
// {spec, exact, note} for any three.js curve; a curve three.js has no numbers for (its own getPoint) is fitted through
// points along it (not exact).
function curveSpec(c, close) {
  var t = c.type;
  if (t === 'LineCurve' || t === 'LineCurve3') return { spec: bezier([v3(c.v1), v3(c.v2)]), exact: true };
  if (t === 'QuadraticBezierCurve' || t === 'QuadraticBezierCurve3') return { spec: bezier([v3(c.v0), v3(c.v1), v3(c.v2)]), exact: true };
  if (t === 'CubicBezierCurve' || t === 'CubicBezierCurve3') return { spec: bezier([v3(c.v0), v3(c.v1), v3(c.v2), v3(c.v3)]), exact: true };
  if (t === 'EllipseCurve' || t === 'ArcCurve') { var e = ellipseSpec(c); return e ? { spec: e, exact: true } : { why: 'an ellipse arc of no angle' }; }
  if (t === 'CatmullRomCurve3') { var cr = catmullSpec(c); return cr ? { spec: cr, exact: true } : { why: 'a Catmull-Rom curve with fewer than 2 points' }; }
  if (t === 'SplineCurve') { var sp = splineSpec(c); return sp ? { spec: sp, exact: true } : { why: 'a spline curve with fewer than 2 points' }; }
  if (Array.isArray(c.curves) && (t === 'CurvePath' || t === 'Path' || t === 'Shape' || c.curves.length)) {
    var segs = [], exact = true, notes = [];
    for (var i = 0; i < c.curves.length; i++) {
      var s = curveSpec(c.curves[i], false);
      if (!s.spec) { if (s.why) notes.push(s.why); continue; }
      exact = exact && s.exact;
      if (s.note) notes.push(s.note);
      segs.push(s.spec);
    }
    if (!segs.length) return { why: 'a path with no curves' };
    return { spec: { k: 'poly', s: segs, close: !!(close || c.autoClose) }, exact: exact, note: notes.join('; ') || undefined };
  }
  if (isNurbsCurve(c)) {
    var kn = c.knots.slice(1, c.knots.length - 1), pts = c.controlPoints.map(function (p) { return [p.x, p.y, p.z, p.w]; });
    var spec = nurbs(c.degree, pts, kn), a = c.startKnot || 0, b = c.endKnot === undefined ? c.knots.length - 1 : c.endKnot;
    if (a !== 0 || b !== c.knots.length - 1) spec.trim = [c.knots[a], c.knots[b]];
    return { spec: spec, exact: true };
  }
  if (isCurve(c)) {
    var pp = c.getPoints(200), flat = [];
    pp.forEach(function (p) { flat.push(p.x, p.y, p.z === undefined ? 0 : p.z); });
    var f = pp[0], g = pp[pp.length - 1], shut = Math.abs(f.x - g.x) + Math.abs(f.y - g.y) + Math.abs((f.z || 0) - (g.z || 0)) < 1e-9;
    return { spec: { k: 'fit', p: flat, closed: shut || !!close }, exact: false,
             note: (t || 'a curve') + ' has no numbers of its own (only getPoint): a curve through 200 points along it (approximated)' };
  }
  return { why: 'not a three.js curve' };
}
function shapeSpec(shape) {
  var o = curveSpec(shape, true);
  if (!o.spec) return o;
  var holes = [], exact = o.exact, notes = o.note ? [o.note] : [];
  (shape.holes || []).forEach(function (h) {
    var s = curveSpec(h, true);
    if (s.spec) { holes.push(s.spec); exact = exact && s.exact; if (s.note) notes.push(s.note); }
  });
  return { spec: { outer: o.spec, holes: holes }, exact: exact, note: notes.join('; ') || undefined };
}

// ---- geometry -> spec (three.js's local coordinates)
function specOf(g, o) {
  var p = g.parameters || {}, t = g.type;
  var pos = g.getAttribute ? g.getAttribute('position') : null;
  // (RoundedBoxGeometry moves its own box's vertices after the box set them: only its version says anything.)
  if (pos && (pos.version !== (g.__dnVersion || 0) || (t !== 'RoundedBoxGeometry' && g.__dnAsMade && !g.__dnAsMade())))
    return { why: 'its vertices were changed after it was made (only its own parameters, moves, turns and scales can be followed)' };
  function deg(x, d) { return x === undefined ? d : x; }
  switch (t) {
  case 'BoxGeometry': return { spec: { type: 'box', w: p.width, h: p.height, d: p.depth } };
  case 'RoundedBoxGeometry': return { spec: { type: 'roundedBox', w: p.width, h: p.height, d: p.depth, r: p.radius } };
  case 'SphereGeometry':
    return { spec: { type: 'sphere', r: p.radius, ps: deg(p.phiStart, 0), pl: deg(p.phiLength, 2 * Math.PI), ts: deg(p.thetaStart, 0), tl: deg(p.thetaLength, Math.PI) } };
  case 'CylinderGeometry':
    return { spec: { type: 'cylinder', rt: p.radiusTop, rb: p.radiusBottom, h: p.height, open: !!p.openEnded, ts: deg(p.thetaStart, 0), tl: deg(p.thetaLength, 2 * Math.PI) } };
  case 'ConeGeometry':
    return { spec: { type: 'cylinder', rt: 0, rb: p.radius, h: p.height, open: !!p.openEnded, ts: deg(p.thetaStart, 0), tl: deg(p.thetaLength, 2 * Math.PI) } };
  case 'TorusGeometry':
    return { spec: { type: 'torus', R: p.radius, r: p.tube, arc: deg(p.arc, 2 * Math.PI), ts: deg(p.thetaStart, 0), tl: deg(p.thetaLength, 2 * Math.PI) } };
  case 'CircleGeometry': return { spec: { type: 'circle', r: p.radius, ts: deg(p.thetaStart, 0), tl: deg(p.thetaLength, 2 * Math.PI) } };
  case 'RingGeometry': return { spec: { type: 'ring', ri: p.innerRadius, ro: p.outerRadius, ts: deg(p.thetaStart, 0), tl: deg(p.thetaLength, 2 * Math.PI) } };
  case 'PlaneGeometry': return { spec: { type: 'plane', w: p.width, h: p.height } };
  case 'LatheGeometry': {
    var s = { type: 'lathe', ps: deg(p.phiStart, 0), pl: deg(p.phiLength, 2 * Math.PI) }, prof = (g.userData && g.userData.profile) || o.profile;
    if (prof) {
      var c = curveSpec(prof, false);
      if (!c.spec) return { why: 'profile: ' + c.why };
      s.profile = c.spec;
      return { spec: s, exact: c.exact, note: c.note || 'revolved from its profile curve (smooth)' };
    }
    s.pts = [];
    (p.points || []).forEach(function (q) { s.pts.push(q.x, q.y); });
    return { spec: s, note: 'a lathe\'s points are a polyline: revolved as one (give {profile: curve} or geometry.userData.profile for a smooth one)' };
  }
  case 'ShapeGeometry': {
    var shapes = Array.isArray(p.shapes) ? p.shapes : [p.shapes], list = [], ex = true, notes = [];
    for (var i = 0; i < shapes.length; i++) {
      var ss = shapeSpec(shapes[i]);
      if (!ss.spec) return { why: ss.why };
      list.push(ss.spec); ex = ex && ss.exact; if (ss.note) notes.push(ss.note);
    }
    return { spec: { type: 'shape', shapes: list }, exact: ex, note: notes.join('; ') || undefined };
  }
  case 'ExtrudeGeometry':
  case 'TextGeometry': {
    var op = p.options || {}, sh = Array.isArray(p.shapes) ? p.shapes : [p.shapes], out = [], exa = true, nts = [];
    for (var k = 0; k < sh.length; k++) {
      var e = shapeSpec(sh[k]);
      if (!e.spec) return { why: e.why };
      out.push(e.spec); exa = exa && e.exact; if (e.note) nts.push(e.note);
    }
    var spec = { type: 'extrude', shapes: out, depth: deg(op.depth, 1) };
    var bevelOn = op.bevelEnabled === undefined ? true : !!op.bevelEnabled;
    if (op.extrudePath) {
      var path = curveSpec(op.extrudePath, false);
      if (!path.spec) return { why: 'extrudePath: ' + path.why };
      var steps = deg(op.steps, 1), closed = op.extrudePath.isCatmullRomCurve3 ? op.extrudePath.closed : false;
      var fr = op.extrudePath.computeFrenetFrames(steps, closed);
      spec.path = path.spec;
      spec.frame = { p: v3(op.extrudePath.getPointAt(0)), n: v3(fr.normals[0]), b: v3(fr.binormals[0]) };
      exa = false;
    } else if (bevelOn) {
      var bt = deg(op.bevelThickness, 0.2);
      spec.bevel = { t: bt, s: deg(op.bevelSize, bt - 0.1), o: deg(op.bevelOffset, 0), n: deg(op.bevelSegments, 3) };
    }
    return { spec: spec, exact: exa, note: nts.join('; ') || undefined };
  }
  case 'TubeGeometry': {
    var pa = curveSpec(p.path, false);
    if (!pa.spec) return { why: 'path: ' + pa.why };
    return { spec: { type: 'tube', path: pa.spec, r: deg(p.radius, 1), closedFlag: !!p.closed }, exact: pa.exact, note: pa.note };
  }
  }
  // Roadmap item 10: forms with no exact NURBS are made again the way they are generated, and measured against
  // three.js's own points (spec.check): a rebuild within the model's tolerance counts as made.
  if (t === 'CapsuleGeometry') {
    // Half a circle, a line, half a circle, turned round the axis: exact.
    var cr = deg(p.radius, 1), ch = deg(p.height === undefined ? p.length : p.height, 1), prof2 = new T.Path();
    if (!(cr > 0) || !(ch >= 0)) return { why: 'a capsule with no radius' };
    prof2.absarc(0, -ch / 2, cr, -Math.PI / 2, 0, false);
    prof2.absarc(0, ch / 2, cr, 0, Math.PI / 2, false);
    var cp = curveSpec(prof2, false);
    if (!cp.spec) return { why: 'profile: ' + cp.why };
    return { spec: { type: 'lathe', ps: 0, pl: 2 * Math.PI, profile: cp.spec }, exact: cp.exact };
  }
  if (t === 'TorusKnotGeometry') {
    // three.js makes it as rings of radius `tube` round the knot's curve: a circle swept along that curve.
    var kr = deg(p.radius, 1), kt = deg(p.tube, 0.4), kp = deg(p.p, 2), kq = deg(p.q, 3);
    var gcd = function (a, b) { return b ? gcd(b, a % b) : a; };
    if (!(kr > 0) || !(kt > 0)) return { why: 'a torus knot with no radius or no tube' };
    if (kp !== Math.round(kp) || kq !== Math.round(kq) || kp < 1 || kq < 1 || gcd(kp, kq) !== 1)
      return { why: 'a torus knot whose p and q are not whole numbers without a common factor (its curve runs over itself): kept as a mesh' };
    var kn = Math.max(128, Math.min(2048, 64 * (kp + kq))), kpts = [];
    for (var ki = 0; ki < kn; ki++) {
      var ku = ki / kn * kp * 2 * Math.PI, kcs = Math.cos(kq / kp * ku);
      kpts.push(kr * (2 + kcs) * 0.5 * Math.cos(ku), kr * (2 + kcs) * Math.sin(ku) * 0.5, kr * Math.sin(kq / kp * ku) * 0.5);
    }
    return { spec: { type: 'tube', path: { k: 'fit', p: kpts, closed: true }, r: kt, check: sampled(pos, 400), checkOf: 'three.js\'s vertices',
                     rebuilt: 'rebuilt as a circle of radius ' + kt + ' swept along the knot\'s curve (a curve through ' + kn + ' of its points)' },
             exact: false };
  }
  if (/hedronGeometry$/.test(t || '') || t === 'ConvexGeometry') {
    // Flat faces already: each a plane, joined (exact). A polyhedron made finer (detail) is a ball of many small
    // faces: as: 'nurbs' makes those too, 'auto' keeps the mesh.
    var fl = flatSpec(g);
    if (!fl) return { why: 'a polyhedron with no triangles' };
    var tris = fl.f.length / 3, detail = deg(p.detail, 0);
    if (tris > 2000) return { why: 'a polyhedron of ' + tris + ' flat faces: kept as a mesh (for a round ball use SphereGeometry)' };
    if (detail > 0)
      return { spec: fl, exact: false, note: 'detail ' + detail + ': ' + tris + ' small flat faces (as: \'auto\' keeps the mesh; for a round ball use SphereGeometry)' };
    return { spec: fl };
  }
  if (t === 'ParametricGeometry') {
    var fn = p.func, sl = Math.max(1, deg(p.slices, 8) | 0), st = Math.max(1, deg(p.stacks, 8) | 0);
    if (typeof fn !== 'function') return { why: 'a ParametricGeometry without its function (give dn.addThree the NURBSSurface itself)' };
    // The function's points, four times as close as three.js's own (32 to 256 spans each way, in eights): the
    // surface is put through as few of them as keep it within tolerance of the others.
    var eights = function (n) { return 8 * Math.ceil(Math.max(32, Math.min(256, 4 * n)) / 8); };
    var gu = eights(sl), gv = eights(st), gp = [], q3 = new T.Vector3(), chk = [];
    for (var gj = 0; gj <= gv; gj++)
      for (var gi = 0; gi <= gu; gi++) {
        fn(gi / gu, gj / gv, q3);
        if (!isFinite(q3.x) || !isFinite(q3.y) || !isFinite(q3.z)) return { why: 'its function gives a point that is not a number at u ' + gi / gu + ', v ' + gj / gv };
        gp.push(q3.x, q3.y, q3.z);
      }
    // Points between those, to measure against: the middles of the cells, about 6000 of them, some in every row and
    // every column of cells (a function with a crease along one u or v is off only in the cells beside the crease).
    var each = Math.max(1, Math.ceil(gu / Math.max(8, Math.floor(6000 / gv)))), chkAt = [];
    for (var cj = 0; cj < gv; cj++)
      for (var ci = cj % each; ci < gu; ci += each) {
        fn((ci + 0.5) / gu, (cj + 0.5) / gv, q3);
        if (isFinite(q3.x) && isFinite(q3.y) && isFinite(q3.z)) { chk.push(q3.x, q3.y, q3.z); chkAt.push(ci, cj); }
      }
    return { spec: { type: 'grid', nu: gu + 1, nv: gv + 1, p: gp, check: chk, checkAt: chkAt, checkOf: 'its function', rebuilt: '' }, exact: false };
  }
  return { why: (t || 'a BufferGeometry') + ' has no NURBS form here' };
}
// At most `most` of a position attribute's points, spread evenly: [x, y, z, ...].
function sampled(pos, most) {
  var out = [];
  if (!pos || !pos.count) return out;
  var step = Math.max(1, Math.ceil(pos.count / most));
  for (var i = 0; i < pos.count; i += step) out.push(pos.getX(i), pos.getY(i), pos.getZ(i));
  return out;
}
// A geometry's triangles as they are: { type: 'flat', v: [x, y, z ...], f: [a, b, c ...] }.
function flatSpec(g) {
  var pos = g.getAttribute ? g.getAttribute('position') : null, idx = g.index, v = [], f = [];
  if (!pos || pos.count < 3) return null;
  for (var i = 0; i < pos.count; i++) v.push(pos.getX(i), pos.getY(i), pos.getZ(i));
  if (idx) for (var k = 0; k + 2 < idx.count; k += 3) f.push(idx.getX(k), idx.getX(k + 1), idx.getX(k + 2));
  else for (var n = 0; n + 2 < pos.count; n += 3) f.push(n, n + 1, n + 2);
  return f.length ? { type: 'flat', v: v, f: f } : null;
}
function surfaceSpec(s) {
  var rows = s.controlPoints.map(function (row) { var r = []; row.forEach(function (q) { r.push(q.x, q.y, q.z, q.w === undefined ? 1 : q.w); }); return r; });
  return { type: 'nurbsSurface', du: s.degree1, dv: s.degree2, cv: rows, ku: s.knots1.slice(1, s.knots1.length - 1), kv: s.knots2.slice(1, s.knots2.length - 1) };
}
// The matrix a geometry's own moves and turns since it was made (geometry.translate, rotateX, scale, center, applyMatrix4).
function geometryMatrix(g) { return g.__dnApplied || null; }

function addThree(obj, o, as, P) {
  var parts = [], meshed = [], skipped = [], nurbsItems = [], meshItems = [];
  var loose = !(obj.isObject3D || obj.isBufferGeometry);
  function entry(spec, matrix, name, colour, label, geometry, fallback) {
    nurbsItems.push({ spec: spec.spec, m: matrix ? Array.prototype.slice.call(matrix.elements) : null, name: name || '', color: colour,
                      label: label, geometry: geometry, note: spec.note || '', exact: spec.exact !== false, fallback: fallback });
  }
  if (loose) {
    var name = o.name || '';
    if (isNurbsSurface(obj)) entry({ spec: surfaceSpec(obj) }, null, name, P.colour, 'NURBSSurface', 'NURBSSurface', null);
    else if ((obj.isShapePath || obj.type === 'ShapePath') && typeof obj.toShapes === 'function') {
      obj.toShapes().forEach(function (sh, i) { addLooseShape(sh, 'ShapePath shape ' + i); });
    } else if (isCurve(obj)) {
      if (obj.type === 'Shape' && obj.holes && obj.holes.length) addLooseShape(obj, 'Shape');
      else {
        var c = curveSpec(obj, false);
        if (!c.spec) throw new Error('dn.addThree: ' + c.why);
        entry({ spec: { type: 'curve', c: c.spec }, exact: c.exact, note: c.note }, null, name, P.colour, obj.type || 'Curve', obj.type || 'Curve', null);
      }
    } else if (Array.isArray(obj)) {
      obj.forEach(function (x, i) {
        if (isCurve(x)) { var cc = curveSpec(x, false); if (cc.spec) entry({ spec: { type: 'curve', c: cc.spec }, exact: cc.exact, note: cc.note }, null, name, P.colour, (x.type || 'Curve') + ' ' + i, x.type || 'Curve', null); else skipped.push(i + ': ' + cc.why); }
        else skipped.push(i + ': not a curve');
      });
    } else {
      throw new Error('dn.addThree: give a three.js Mesh, Group, Scene, Object3D or BufferGeometry, a curve (LineCurve3, CatmullRomCurve3, Path, Shape, NURBSCurve ...), a ShapePath, or a NURBSSurface');
    }
  } else {
    var c2 = P.collect(obj, o, P.colour, function (geom, matrix, nm, material, label, colour) {
      var s = specOf(geom, o);
      if (!s.spec) { meshed.push(label + ' (' + (geom.type || 'BufferGeometry') + '): ' + s.why); return false; }
      var gm = geometryMatrix(geom), M = matrix ? matrix.clone() : new T.Matrix4();
      if (gm) M.multiply(gm);
      entry(s, M, nm, colour, label, geom.type, [geom, matrix, nm, material, label]);
      return true;
    });
    meshItems = c2.items;
    skipped = c2.skipped;
  }
  function addLooseShape(sh, label) {
    var s = shapeSpec(sh);
    if (!s.spec) { skipped.push(label + ': ' + s.why); return; }
    [s.spec.outer].concat(s.spec.holes).forEach(function (c, i) {
      entry({ spec: { type: 'curve', c: c }, exact: s.exact, note: s.note }, null, o.name || '', P.colour, label + (i ? ' hole ' + i : ' outline'), 'Shape', null);
    });
  }
  var made = [];
  var opt = { yUp: P.yUp, scale: P.scale, layer: P.layer, auto: as === 'auto' };
  if (nurbsItems.length) {
    var rn = H.threeNurbs(nurbsItems.map(function (n) { return { spec: n.spec, m: n.m, name: n.name, color: n.color, exact: n.exact, note: n.note }; }), opt);
    var its = U.plain(rn.items);
    its.forEach(function (it, k) {
      var n = nurbsItems[k];
      if (it.ok) {
        made = made.concat(it.ids);
        var part = { name: n.name || n.label, geometry: n.geometry, as: 'nurbs', kind: it.kind, ids: it.ids, exact: it.exact, note: it.notes.join('; ') || undefined };
        if (it.rebuilt) part.rebuilt = true;
        if (it.deviation !== undefined) part.deviation = it.deviation;
        parts.push(part);
      } else if (n.fallback) {
        var f = n.fallback, item = P.payload(f[0], f[1], f[2], f[3], f[4], P.colour);
        meshed.push(n.label + ' (' + n.geometry + '): ' + it.why);
        if (typeof item === 'string') skipped.push(item); else meshItems.push(item);
      } else {
        throw new Error('dn.addThree: ' + n.label + ': ' + it.why);
      }
    });
  }
  var r = { made: made }, fromTriangles = [], failed = [];
  if (meshItems.length) {
    var rm = U.R(H.threeMeshes(meshItems, { yUp: P.yUp, scale: P.scale, layer: P.layer, group: '', grouped: false }));
    var kept = [];
    rm.made.forEach(function (id, i) {
      var nm = meshItems[i] && meshItems[i].name || '';
      if (as === 'rebuild') {
        // No way of generating it is left to follow: its triangles into quads, a SubD, NURBS (dn.rebuildMesh).
        try {
          var rb = P.rebuildMesh(id, { quads: o.quads, hardEdges: o.hardEdges });
          var p0 = rb.parts[0];
          var part = { name: nm, as: 'nurbs', kind: 'polysurface', ids: rb.made, exact: false, rebuilt: true,
                       note: 'made from its triangles (not the way it was generated): ' + p0.quads + ' quads asked of QuadRemesh, a SubD of those, its NURBS; ' +
                             (p0.deviation === undefined ? 'not measured' : p0.checked + ' of its vertices lie within ' + Number(p0.deviation.toPrecision(3)) + ' of it') };
          if (p0.deviation !== undefined) part.deviation = p0.deviation;
          parts.push(part);
          kept = kept.concat(rb.made);
          fromTriangles.push(nm || ('mesh ' + i));
          return;
        } catch (e) {
          failed.push((nm || ('mesh ' + i)) + ': could not be rebuilt from its triangles (' + (e && e.message || e) + '); it stays a mesh');
        }
      }
      parts.push({ name: nm, as: 'mesh', kind: 'mesh', ids: [id] });
      kept.push(id);
    });
    r.made = r.made.concat(kept);
    r.triangles = rm.triangles;
    r.dropped = rm.dropped;
  }
  if (!r.made.length) throw new Error('dn.addThree: nothing to add' + (skipped.length ? ' (left out: ' + skipped.slice(0, 5).join(', ') + ')' : ''));
  if (o.group && r.made.length >= 2) H.group(r.made, o.group === true ? '' : String(o.group));
  r = U.R(r);
  r.parts = parts;
  if (as === 'rebuild') {
    // meshed: what stayed a mesh (a rebuild that failed); fromTriangles: what had no way of generating it, and why.
    r.meshed = failed;
    r.fromTriangles = meshed;
  } else {
    r.meshed = meshed;
  }
  r.skipped = skipped;
  return r;
}

// ---- add-ons (examples/jsm), each a module loaded once per engine
var polyfilled = false;
function polyfill() {
  if (polyfilled) return;
  polyfilled = true;
  // OBJLoader uses String.trimStart (ES2019); the engine has trim only.
  if (!String.prototype.trimStart) Object.defineProperty(String.prototype, 'trimStart', { value: function () { return String(this).replace(/^\s+/, ''); }, writable: true, configurable: true });
  if (!String.prototype.trimEnd) Object.defineProperty(String.prototype, 'trimEnd', { value: function () { return String(this).replace(/\s+$/, ''); }, writable: true, configurable: true });
  if (typeof global.TextDecoder === 'undefined') {
    global.TextDecoder = function TextDecoder(label) { this.encoding = 'utf-8'; };
    global.TextDecoder.prototype.decode = function (b) {
      if (b === undefined) return '';
      var u = b instanceof Uint8Array ? b : ArrayBuffer.isView(b) ? new Uint8Array(b.buffer, b.byteOffset, b.byteLength) : new Uint8Array(b);
      var out = '', i = 0;
      while (i < u.length) {
        var c = u[i++], cp;
        if (c < 0x80) cp = c;
        else if (c >= 0xc0 && c < 0xe0) cp = ((c & 31) << 6) | (u[i++] & 63);
        else if (c >= 0xe0 && c < 0xf0) { cp = ((c & 15) << 12) | ((u[i] & 63) << 6) | (u[i + 1] & 63); i += 2; }
        else if (c >= 0xf0) { cp = ((c & 7) << 18) | ((u[i] & 63) << 12) | ((u[i + 1] & 63) << 6) | (u[i + 2] & 63); i += 3; }
        else cp = 0xfffd;
        out += String.fromCodePoint(cp);
      }
      return out;
    };
  }
  if (typeof global.TextEncoder === 'undefined') {
    global.TextEncoder = function TextEncoder() { this.encoding = 'utf-8'; };
    global.TextEncoder.prototype.encode = function (s) {
      var a = [];
      s = String(s === undefined ? '' : s);
      for (var i = 0; i < s.length; i++) {
        var cp = s.codePointAt(i);
        if (cp > 0xffff) i++;
        if (cp < 0x80) a.push(cp);
        else if (cp < 0x800) a.push(0xc0 | (cp >> 6), 0x80 | (cp & 63));
        else if (cp < 0x10000) a.push(0xe0 | (cp >> 12), 0x80 | ((cp >> 6) & 63), 0x80 | (cp & 63));
        else a.push(0xf0 | (cp >> 18), 0x80 | ((cp >> 12) & 63), 0x80 | ((cp >> 6) & 63), 0x80 | (cp & 63));
      }
      return new Uint8Array(a);
    };
  }
  if (typeof global.DOMParser === 'undefined') global.DOMParser = XmlParser;
}
// A small XML reader with the part of the DOM SVGLoader uses (elements, attributes, style="", <use> by id, gradients'
// querySelectorAll); no CSS <style> sheets (their class rules are not applied).
function decodeXml(s) {
  return s.replace(/&(#x[0-9a-f]+|#[0-9]+|amp|lt|gt|quot|apos);/gi, function (m, e) {
    if (e[0] === '#') return String.fromCodePoint(e[1] === 'x' || e[1] === 'X' ? parseInt(e.slice(2), 16) : parseInt(e.slice(1), 10));
    return { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'" }[e.toLowerCase()];
  });
}
function XmlElement(name, attrs, parent) {
  this.nodeType = 1; this.nodeName = name; this.tagName = name; this.localName = name.replace(/^.*:/, '');
  this.attributes = attrs; this.childNodes = []; this.children = []; this.parentNode = parent || null;
  var st = {};
  (attrs.style || '').split(';').forEach(function (d) { var k = d.indexOf(':'); if (k > 0) st[d.slice(0, k).trim()] = d.slice(k + 1).trim(); });
  this.style = new Proxy(st, { get: function (t, k) { return typeof k === 'string' && Object.prototype.hasOwnProperty.call(t, k) ? t[k] : (k === 'getPropertyValue' ? function (n) { return t[n] || ''; } : ''); } });
}
XmlElement.prototype = {
  getAttribute: function (n) { return Object.prototype.hasOwnProperty.call(this.attributes, n) ? this.attributes[n] : null; },
  hasAttribute: function (n) { return Object.prototype.hasOwnProperty.call(this.attributes, n); },
  getAttributeNS: function (ns, n) { var a = this.attributes; return a['xlink:' + n] !== undefined ? a['xlink:' + n] : null; },
  get textContent() { return this.childNodes.map(function (c) { return c.textContent; }).join(''); },
  get viewportElement() { var n = this; while (n.parentNode && n.parentNode.nodeType === 1) n = n.parentNode; return n; },
  get firstChild() { return this.childNodes[0] || null; },
  descendants: function (f, out) { this.children.forEach(function (c) { if (f(c)) out.push(c); c.descendants(f, out); }); return out; },
  querySelectorAll: function (sel) { var names = sel.split(',').map(function (s) { return s.trim(); }); return this.descendants(function (c) { return names.indexOf(c.nodeName) >= 0; }, []); },
  getElementsByTagName: function (n) { return this.descendants(function (c) { return n === '*' || c.nodeName === n; }, []); },
  getElementById: function (id) { var r = this.descendants(function (c) { return c.attributes.id === id; }, []); return r[0] || null; }
};
function XmlParser() {}
XmlParser.prototype.parseFromString = function (text, type) {
  text = String(text).replace(/<\?[\s\S]*?\?>/g, '').replace(/<!--[\s\S]*?-->/g, '').replace(/<!DOCTYPE[^>[]*(\[[\s\S]*?\])?\s*>/gi, '');
  var doc = { nodeType: 9, childNodes: [], children: [], documentElement: null }, stack = [doc];
  var re = /<!\[CDATA\[([\s\S]*?)\]\]>|<(\/?)([^\s/>]+)((?:\s+[^\s=>]+\s*=\s*(?:"[^"]*"|'[^']*'))*)\s*(\/?)>|([^<]+)/g, m;
  while ((m = re.exec(text))) {
    var top = stack[stack.length - 1];
    if (m[1] !== undefined || m[6] !== undefined) {
      var tx = m[1] !== undefined ? m[1] : decodeXml(m[6]);
      if (top !== doc) top.childNodes.push({ nodeType: 3, nodeName: '#text', nodeValue: tx, textContent: tx, parentNode: top });
    } else if (m[2] === '/') {
      if (stack.length > 1) stack.pop();
    } else {
      var attrs = {}, ar = /([^\s=]+)\s*=\s*(?:"([^"]*)"|'([^']*)')/g, a;
      while ((a = ar.exec(m[4] || ''))) attrs[a[1]] = decodeXml(a[2] !== undefined ? a[2] : a[3]);
      var el = new XmlElement(m[3], attrs, top === doc ? doc : top);
      top.childNodes.push(el); top.children.push(el);
      if (top === doc && !doc.documentElement) doc.documentElement = el;
      if (!m[5]) stack.push(el);
    }
  }
  doc.querySelectorAll = function (sel) { return doc.documentElement ? [doc.documentElement].filter(function (e) { return sel.split(',').map(function (s) { return s.trim(); }).indexOf(e.nodeName) >= 0; }).concat(doc.documentElement.querySelectorAll(sel)) : []; };
  doc.getElementById = function (id) { return doc.documentElement ? (doc.documentElement.attributes.id === id ? doc.documentElement : doc.documentElement.getElementById(id)) : null; };
  return doc;
};
var modules = {};
function addon(name) {
  var key = String(name);
  if (modules[key]) return modules[key];
  polyfill();
  var m = H.threeAddon(key);
  modules[key] = m;
  return m;
}

// ---- fonts from the system (Qt), as three.js Font objects; glyphs read when a text first uses them
function font(family, o) {
  o = o || {};
  var weight = typeof o.weight === 'number' ? o.weight : (o.bold || o.weight === 'bold') ? 700 : 400, italic = !!o.italic;
  var data = U.plain(H.threeFont(family === undefined || family === null ? '' : String(family), weight, italic));
  var fam = data.original_font_information.asked;
  var cache = {};
  data.glyphs = new Proxy(cache, {
    get: function (t, k) {
      if (typeof k !== 'string') return undefined;
      if (Object.prototype.hasOwnProperty.call(t, k)) return t[k];
      var g = U.plain(H.threeGlyph(fam, weight, italic, k));
      t[k] = g && g.ha !== undefined ? g : undefined;
      return t[k];
    },
    has: function (t, k) { return typeof k === 'string' && this.get(t, k) !== undefined; }
  });
  var F = addon('loaders/FontLoader').Font;
  var f = new F(data);
  if (data.substituted) U.note('dn.three.font: no font ' + fam + ' here; ' + data.substituted + ' used');
  return f;
}

return { addThree: addThree, addon: addon, addons: function () { return U.plain(H.threeAddons()); }, font: font,
         specOf: specOf, curveSpec: curveSpec };
})
)DNJS";
}

}  // namespace dn::code
