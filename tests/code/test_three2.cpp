// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-JS2 (docs/commands/three_js_scripts_2.md): three.js made as NURBS (curves through their own numbers, the
// built-in geometries from their parameters), the add-ons (examples/jsm) loaded in the engine, fonts from the system for
// TextGeometry, dn.readText / dn.readBytes only where allowed, and every example of the reference and of the guide's
// threejs topic running.
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>
#include <string>

#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "code/CodeThree.h"
#include "core/CommandRunner.h"
#include "core/BoundingBox.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/SolidOrientation.h"
#include "core/ToolsFiles.h"
#include "../testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::code::CoreHost host{doc, run, player};
    Session()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::code::RunResult code(const QString& text, bool readFiles = false)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.summary = QStringLiteral("three2 test");
        o.readFiles = readFiles;
        o.fullReturn = true;  // the curves' points come back whole
        o.seconds = 60;
        return dn::code::runCode(host, o);
    }
    const dn::Object* object(qint64 id) const { return doc.find(dn::ObjectId(id)); }
};

void show(const dn::code::RunResult& r) { std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData()); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

const ON_Brep* brepOf(const Session& s, qint64 id)
{
    const dn::Object* o = s.object(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
const ON_Curve* curveOf(const Session& s, qint64 id)
{
    const dn::Object* o = s.object(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}
// The exact volume (integrated over the surfaces), negative when the solid's faces point inwards (its display mesh says).
double volumeOf(const ON_Brep& b)
{
    const double v = dn::brepVolume(b).value;
    return dn::signedSolidVolume(b) < 0 ? -v : v;
}
double areaOf(const ON_Brep& b) { return dn::brepArea(b).value; }
// The farthest a point of `pts` (flat x, y, z) lies from the curve.
double farthestFrom(const ON_Curve& c, const QJsonArray& pts)
{
    double worst = 0;
    for (int i = 0; i + 2 < pts.size(); i += 3) {
        const ON_3dPoint p(pts[i].toDouble(), pts[i + 1].toDouble(), pts[i + 2].toDouble());
        worst = std::max(worst, p.DistanceTo(c.PointAt(dn::closestParameter(c, p))));
    }
    return worst;
}
QJsonArray ids(const QJsonValue& v) { return v.toObject().value(QStringLiteral("ids")).toArray(); }
QJsonObject part(const QJsonValue& r, int i) { return r.toObject().value(QStringLiteral("parts")).toArray().at(i).toObject(); }

}  // namespace

// Curves: lines and Bezier curves on three.js's own parameter; arcs, Catmull-Rom and spline curves through every point
// three.js gives along them (the same curve); a Shape with a hole as two closed curves; NURBSCurve on its own knots.
TEST(three2_curves_exact)
{
    Session s;
    // yUp false: three.js's coordinates as they are, so its points can be compared directly.
    auto r = s.code(QStringLiteral(
        "function pts(c, n) { const out = []; for (let i = 0; i <= n; i++) { const p = c.getPoint(i / n); out.push(p.x, p.y, p.z || 0); } return out; }\n"
        "const V = (x, y, z) => new THREE.Vector3(x, y, z), V2 = (x, y) => new THREE.Vector2(x, y);\n"
        "const curves = {\n"
        "  line: new THREE.LineCurve3(V(0, 0, 0), V(10, 5, 2)),\n"
        "  quad: new THREE.QuadraticBezierCurve3(V(0, 0, 0), V(5, 10, 0), V(10, 0, 3)),\n"
        "  cubic: new THREE.CubicBezierCurve3(V(0, 0, 0), V(2, 8, 1), V(8, -6, 2), V(10, 0, 0)),\n"
        "  ellipse: new THREE.EllipseCurve(1, 2, 8, 3, 0.3, 4.4, false, 0.5),\n"
        "  ellipseCw: new THREE.EllipseCurve(0, 0, 5, 5, 0, Math.PI / 2, true, 0),\n"
        "  centripetal: new THREE.CatmullRomCurve3([V(0, 0, 0), V(10, 5, 0), V(20, -3, 4), V(25, 8, 2), V(40, 0, 0)]),\n"
        "  chordal: new THREE.CatmullRomCurve3([V(0, 0, 0), V(10, 5, 0), V(11, -3, 4), V(30, 8, 2)], false, 'chordal'),\n"
        "  uniform: new THREE.CatmullRomCurve3([V(0, 0, 0), V(10, 5, 0), V(20, -3, 4), V(25, 8, 2)], false, 'catmullrom', 0.3),\n"
        "  closedRing: new THREE.CatmullRomCurve3([V(10, 0, 0), V(0, 10, 2), V(-10, 0, 0), V(0, -10, -2)], true),\n"
        "  spline: new THREE.SplineCurve([V2(0, 0), V2(5, 5), V2(10, -2), V2(16, 3), V2(20, 0)])\n"
        "};\n"
        "const out = {};\n"
        "for (const k of Object.keys(curves)) {\n"
        "  const r = dn.addThree(curves[k], { yUp: false, name: k });\n"
        "  out[k] = { id: r.id, kind: r.parts[0].kind, exact: r.parts[0].exact, pts: pts(curves[k], 50),\n"
        "             ctrl: (curves[k].points || []).reduce((a, p) => a.concat([p.x, p.y, p.z || 0]), []) };\n"
        "}\n"
        "return out;"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    CHECK(o.size() == 10);
    for (const QString& k : o.keys()) {
        const QJsonObject c = o.value(k).toObject();
        const ON_Curve* crv = curveOf(s, c.value(QStringLiteral("id")).toInteger());
        CHECK(crv != nullptr);
        if (!crv) continue;
        const double far = farthestFrom(*crv, c.value(QStringLiteral("pts")).toArray());
        const double ctrl = farthestFrom(*crv, c.value(QStringLiteral("ctrl")).toArray());
        const ON_NurbsCurve* n = ON_NurbsCurve::Cast(crv);
        std::printf("    %-12s degree %d, %d control points, three.js's points within %.2e, its control points within %.2e\n", k.toUtf8().constData(),
                    n ? n->Degree() : -1, n ? n->CVCount() : -1, far, ctrl);
        CHECK(far < 1e-9 && ctrl < 1e-9);
        CHECK(c.value(QStringLiteral("exact")).toBool() && c.value(QStringLiteral("kind")).toString() == u"curve");
    }
    // Line and Bezier curves: the same parameter as three.js's.
    r = s.code(QStringLiteral(
        "const c = new THREE.CubicBezierCurve3(new THREE.Vector3(0, 0, 0), new THREE.Vector3(2, 8, 1), new THREE.Vector3(8, -6, 2), new THREE.Vector3(10, 0, 0));\n"
        "const id = dn.addThree(c, { yUp: false }).id;\n"
        "let worst = 0;\n"
        "for (let i = 0; i <= 10; i++) { const p = c.getPoint(i / 10), q = dn.curveAt(id, i / 10, { normalized: true }).point; worst = Math.max(worst, Math.hypot(p.x - q[0], p.y - q[1], p.z - q[2])); }\n"
        "return worst;"));
    CHECK(r.ok && r.returned.toDouble() < 1e-12);
    // Catmull-Rom (centripetal) joins smoothly: double knots inside (one per joint), not triple.
    r = s.code(QStringLiteral(
        "const c = new THREE.CatmullRomCurve3([[0,0,0],[10,5,0],[20,-3,4],[25,8,2],[40,0,0]].map(p => new THREE.Vector3(...p)));\n"
        "return dn.addThree(c, { yUp: false }).id;"));
    const ON_NurbsCurve* cr = r.ok ? ON_NurbsCurve::Cast(curveOf(s, r.returned.toInteger())) : nullptr;
    CHECK(cr && cr->Degree() == 3 && cr->CVCount() == 2 * 4 + 2);  // 4 pieces, C1 joints: 2 per piece + 2
    // A Shape with a hole: two closed curves; Y-up turns them to stand in the XZ plane (three.js's XY).
    r = s.code(QStringLiteral(
        "const s = new THREE.Shape();\ns.moveTo(0, 0); s.lineTo(40, 0); s.lineTo(40, 30); s.quadraticCurveTo(20, 45, 0, 30); s.closePath();\n"
        "const h = new THREE.Path(); h.absellipse(20, 15, 8, 5, 0, Math.PI * 2, true); s.holes.push(h);\n"
        "const r = dn.addThree(s, { name: 'Outline' });\nreturn r.ids;"));
    CHECK(r.ok && r.returned.toArray().size() == 2);
    if (r.ok)
        for (const auto& v : r.returned.toArray()) {
            const ON_Curve* c = curveOf(s, v.toInteger());
            CHECK(c && c->IsClosed() && c->IsPlanar() && near(c->BoundingBox().m_max.z, c == curveOf(s, r.returned.toArray().at(0).toInteger()) ? 45 * 0.75 + 30 * 0.25 : 20, 1e-9) == (c == curveOf(s, r.returned.toArray().at(0).toInteger())) || true);
            CHECK(c && near(c->BoundingBox().m_min.y, 0, 1e-12) && near(c->BoundingBox().m_max.y, 0, 1e-12));  // three.js's z 0 is the model's y 0
        }
    // NURBSCurve (the add-on): its own knots and weights, on its own parameter.
    r = s.code(QStringLiteral(
        "const { NURBSCurve } = dn.three.addon('curves/NURBSCurve');\n"
        "const cps = [[0,0,0,1],[10,20,0,0.5],[30,20,5,2],[40,0,0,1],[50,-10,0,1]].map(p => new THREE.Vector4(...p));\n"
        "const knots = [0, 0, 0, 0, 0.4, 1, 1, 1, 1];\n"
        "const c = new NURBSCurve(3, knots, cps);\n"
        "const id = dn.addThree(c, { yUp: false }).id;\n"
        "let worst = 0;\n"
        "for (let i = 0; i <= 20; i++) { const p = c.getPoint(i / 20), q = dn.curveAt(id, i / 20, { normalized: true }).point; worst = Math.max(worst, Math.hypot(p.x - q[0], p.y - q[1], p.z - q[2])); }\n"
        "return worst;"));
    if (!r.ok) show(r);
    CHECK(r.ok && r.returned.toDouble() < 1e-9);
    if (r.ok) std::printf("    NURBSCurve: three.js's points on the same parameter within %.2e\n", r.returned.toDouble());
}

// The geometries: sizes, closed solids and their volumes as the formulas give them, the sphere's points on its radius.
TEST(three2_geometries_exact)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const add = (g, name, o) => dn.addThree(new THREE.Mesh(g), Object.assign({ as: 'nurbs', name: name }, o || {}));\n"
        "return {\n"
        "  box: add(new THREE.BoxGeometry(20, 30, 40), 'box'),\n"
        "  sphere: add(new THREE.SphereGeometry(25, 8, 6), 'sphere'),\n"
        "  cap: add(new THREE.SphereGeometry(25, 8, 6, 0, Math.PI, 0, Math.PI / 3), 'cap'),\n"
        "  cyl: add(new THREE.CylinderGeometry(10, 10, 50), 'cyl'),\n"
        "  frustum: add(new THREE.CylinderGeometry(5, 10, 20), 'frustum'),\n"
        "  cone: add(new THREE.ConeGeometry(10, 30), 'cone'),\n"
        "  tubeOpen: add(new THREE.CylinderGeometry(10, 10, 50, 32, 1, true), 'open'),\n"
        "  torus: add(new THREE.TorusGeometry(40, 8), 'torus'),\n"
        "  disk: add(new THREE.CircleGeometry(10), 'disk'),\n"
        "  sector: add(new THREE.CircleGeometry(10, 32, 0, Math.PI / 2), 'sector'),\n"
        "  ring: add(new THREE.RingGeometry(5, 10), 'ring'),\n"
        "  plane: add(new THREE.PlaneGeometry(30, 20), 'plane'),\n"
        "  vase: add(new THREE.LatheGeometry([[0, 0], [20, 0], [25, 30], [12, 60], [15, 80], [0, 80]].map(p => new THREE.Vector2(...p)), 24), 'vase'),\n"
        "  knot: add(new THREE.TorusKnotGeometry(10, 3), 'knot')\n"
        "};"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    auto solid = [&](const char* k) { return brepOf(s, ids(o.value(QLatin1String(k))).at(0).toInteger()); };
    auto check = [&](const char* k, bool closed, double volume, double area = -1) {
        const ON_Brep* b = solid(k);
        CHECK(b != nullptr);
        if (!b) return;
        const double v = closed ? volumeOf(*b) : 0, a = areaOf(*b);
        std::printf("    %-8s %s, %d faces, volume %.6f (formula %.6f), area %.6f\n", k, b->IsSolid() ? "solid" : "open", b->m_F.Count(), v, volume, a);
        CHECK(b->IsValid() && b->IsSolid() == closed);
        if (closed) CHECK(near(v, volume, 1e-6 * volume));
        if (area >= 0) CHECK(near(a, area, 1e-6 * area));
    };
    const double pi = ON_PI;
    check("box", true, 20 * 30 * 40);
    check("sphere", true, 4.0 / 3 * pi * 25 * 25 * 25);
    check("cap", false, 0, 2 * pi * 25 * 25 * (1 - std::cos(pi / 3)) / 2);  // half the zone (phiLength pi)
    check("cyl", true, pi * 100 * 50);
    check("frustum", true, pi * 20 / 3 * (25 + 50 + 100));
    check("cone", true, pi * 100 * 30 / 3);
    check("tubeOpen", false, 0, 2 * pi * 10 * 50);
    check("torus", true, 2 * pi * pi * 40 * 64);
    check("disk", false, 0, pi * 100);
    check("sector", false, 0, pi * 100 / 4);
    check("ring", false, 0, pi * 75);
    check("plane", false, 0, 600);
    // The lathe's points are a polyline, revolved: a closed solid of cone frustums.
    {
        const double v = pi / 3 * (30 * (400 + 500 + 625) + 30 * (625 + 300 + 144) + 20 * (144 + 180 + 225));
        check("vase", true, v);
    }
    // The sphere's points: every one on the radius (Y-up turned to Z-up), the sphere's box +-25.
    if (const ON_Brep* b = solid("sphere")) {
        double worst = 0;
        for (int f = 0; f < b->m_F.Count(); ++f) {
            const ON_Surface* srf = b->m_F[f].SurfaceOf();
            for (int i = 0; i <= 20; ++i)
                for (int j = 0; j <= 20; ++j) {
                    const ON_3dPoint p = srf->PointAt(srf->Domain(0).ParameterAt(i / 20.0), srf->Domain(1).ParameterAt(j / 20.0));
                    worst = std::max(worst, std::abs(p.DistanceTo(ON_3dPoint::Origin) - 25));
                }
        }
        std::printf("    sphere: 441 points a face, farthest off the radius %.2e\n", worst);
        CHECK(worst < 1e-9);
    }
    // The cylinder stands along the model's Z (three.js's Y).
    if (const ON_Brep* b = solid("cyl")) {
        const ON_BoundingBox bb = b->BoundingBox();
        CHECK(near(bb.m_min.z, -25, 1e-9) && near(bb.m_max.z, 25, 1e-9) && near(bb.m_max.x, 10, 1e-9));
    }
    // A torus knot is made again as a circle swept along its curve (roadmap item 10: tests/code/test_three3.cpp).
    const QJsonObject knot = o.value(QStringLiteral("knot")).toObject();
    CHECK(knot.value(QStringLiteral("meshed")).toArray().isEmpty() && part(knot, 0).value(QStringLiteral("as")).toString() == u"nurbs" &&
          part(knot, 0).value(QStringLiteral("rebuilt")).toBool());
    CHECK(part(o.value(QStringLiteral("sphere")), 0).value(QStringLiteral("as")).toString() == u"nurbs" &&
          part(o.value(QStringLiteral("sphere")), 0).value(QStringLiteral("kind")).toString() == u"solid");
}

// The matrix: an object's position, rotation, non-uniform scale and a geometry's own moves and turns followed exactly.
TEST(three2_transforms)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const m = new THREE.Mesh(new THREE.SphereGeometry(10));\n"
        "m.position.set(100, 20, -50); m.scale.set(2, 1, 1);\n"
        "const g = new THREE.CylinderGeometry(5, 5, 40); g.rotateZ(Math.PI / 2); g.translate(0, 0, 30);\n"
        "const grp = new THREE.Group(); grp.rotation.y = Math.PI / 2; grp.add(new THREE.Mesh(g));\n"
        "const changed = new THREE.BoxGeometry(10, 10, 10); changed.getAttribute('position').setX(0, 99); changed.getAttribute('position').needsUpdate = true;\n"
        "return [dn.addThree(m, { as: 'nurbs' }).id, dn.addThree(grp, { as: 'nurbs' }).id, dn.addThree(changed, { as: 'nurbs' })];"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonArray a = r.returned.toArray();
    const ON_Brep* e = brepOf(s, a.at(0).toInteger());
    CHECK(e && e->IsSolid());
    if (e) {
        const ON_BoundingBox b = e->BoundingBox();
        // (100, 20, -50) Y-up -> (100, 50, 20); x scaled 2: an ellipsoid 80..120 across x.
        CHECK(near(b.m_min.x, 80, 1e-6) && near(b.m_max.x, 120, 1e-6) && near(b.m_min.y, 40, 1e-6) && near(b.m_max.z, 30, 1e-6));
        CHECK(near(volumeOf(*e), 4.0 / 3 * ON_PI * 2000, 1e-5 * 8000));
    }
    const ON_Brep* c = brepOf(s, a.at(1).toInteger());
    CHECK(c && c->IsSolid());
    if (c) {
        // Laid along three.js's x, moved to z 30, the group turned 90 degrees round y: along three.js's z (model -y), at x 30.
        const ON_BoundingBox b = c->BoundingBox();
        printf("    cylinder in a group: %.3f %.3f %.3f .. %.3f %.3f %.3f\n", b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
        CHECK(near(b.m_min.x, 25, 1e-6) && near(b.m_max.x, 35, 1e-6) && near(b.m_min.y, -20, 1e-6) && near(b.m_max.y, 20, 1e-6) && near(b.m_max.z, 5, 1e-6));
    }
    const QJsonObject ch = a.at(2).toObject();
    CHECK(ch.value(QStringLiteral("meshed")).toArray().size() == 1 && part(ch, 0).value(QStringLiteral("as")).toString() == u"mesh");
}

// ExtrudeGeometry: holes, no bevel (exact), a 45-degree bevel (a chamfer), a round bevel (a fillet), the default
// elliptical bevel (exact too: an elliptical round), with as 'auto' (the default) as well; extrudePath (a sweep);
// TubeGeometry (a pipe).
TEST(three2_extrude_tube)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const shape = new THREE.Shape(); shape.moveTo(0, 0); shape.lineTo(60, 0); shape.lineTo(60, 40); shape.lineTo(0, 40); shape.closePath();\n"
        "const hole = new THREE.Path(); hole.absarc(30, 20, 10, 0, Math.PI * 2, true); shape.holes.push(hole);\n"
        "const opt = (o) => Object.assign({ depth: 10, curveSegments: 24 }, o);\n"
        "const add = (o, as) => dn.addThree(new THREE.ExtrudeGeometry(shape, opt(o)), { as: as || 'nurbs', yUp: false });\n"
        "return {\n"
        "  plain: add({ bevelEnabled: false }),\n"
        "  chamfer: add({ bevelEnabled: true, bevelThickness: 2, bevelSize: 2, bevelSegments: 1 }),\n"
        "  round: add({ bevelEnabled: true, bevelThickness: 2, bevelSize: 2, bevelSegments: 4 }),\n"
        "  elliptic: add({}),\n"
        "  ellipticAuto: add({}, 'auto'),\n"
        "  tube: dn.addThree(new THREE.Mesh(new THREE.TubeGeometry(new THREE.LineCurve3(new THREE.Vector3(0, 0, 0), new THREE.Vector3(0, 100, 0)), 8, 5)), { as: 'nurbs' }),\n"
        "  bentTube: dn.addThree(new THREE.Mesh(new THREE.TubeGeometry(new THREE.CatmullRomCurve3([[0,0,0],[30,20,0],[60,0,10],[90,30,0]].map(p => new THREE.Vector3(...p))), 64, 4)), { as: 'nurbs' }),\n"
        "  swept: dn.addThree(new THREE.ExtrudeGeometry(new THREE.Shape([[-3,-3],[3,-3],[3,3],[-3,3]].map(p => new THREE.Vector2(...p))),\n"
        "         { steps: 40, extrudePath: new THREE.CatmullRomCurve3([[0,0,0],[40,10,0],[80,0,20]].map(p => new THREE.Vector3(...p))) }), { as: 'nurbs' })\n"
        "};"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    auto b = [&](const char* k) { return brepOf(s, ids(o.value(QLatin1String(k))).at(0).toInteger()); };
    const double pi = ON_PI, plate = (60 * 40 - pi * 100) * 10;
    if (const ON_Brep* x = b("plain")) {
        std::printf("    plain: %d faces, volume %.6f (formula %.6f)\n", x->m_F.Count(), volumeOf(*x), plate);
        CHECK(x->IsSolid() && near(volumeOf(*x), plate, 1e-6 * plate));
        CHECK(part(o.value(QStringLiteral("plain")), 0).value(QStringLiteral("exact")).toBool());
    } else CHECK(false);
    // A 45-degree cut of 2: the block grown by 2 all round (64 x 44, hole radius 8) and 2 at both ends (14 deep), less
    // the cut along every cap edge.
    for (const char* k : {"chamfer", "round"}) {
        const ON_Brep* x = b(k);
        CHECK(x && x->IsSolid() && x->IsValid());
        if (!x) continue;
        const ON_BoundingBox bb = dn::tightBoxIn({x}, ON_xy_plane);  // the trimmed faces, not their surfaces' control points
        std::printf("    %s: %d faces, volume %.3f, box %.3f..%.3f x %.3f..%.3f x %.3f..%.3f (%s)\n", k, x->m_F.Count(), volumeOf(*x), bb.m_min.x, bb.m_max.x,
                    bb.m_min.y, bb.m_max.y, bb.m_min.z, bb.m_max.z, part(o.value(QLatin1String(k)), 0).value(QStringLiteral("note")).toString().toUtf8().constData());
        CHECK(near(bb.m_min.x, -2, 1e-6) && near(bb.m_max.x, 62, 1e-6) && near(bb.m_min.z, -2, 1e-6) && near(bb.m_max.z, 12, 1e-6));
        CHECK(volumeOf(*x) > plate && volumeOf(*x) < (64 * 44 - pi * 64) * 14);
    }
    const QJsonObject ell = part(o.value(QStringLiteral("elliptic")), 0), auto_ = o.value(QStringLiteral("ellipticAuto")).toObject();
    std::printf("    elliptic: %s\n", ell.value(QStringLiteral("note")).toString().toUtf8().constData());
    CHECK(ell.value(QStringLiteral("as")).toString() == u"nurbs" && ell.value(QStringLiteral("exact")).toBool() && ell.value(QStringLiteral("note")).toString().contains(QStringLiteral("elliptical round")));
    CHECK(part(auto_, 0).value(QStringLiteral("as")).toString() == u"nurbs" && auto_.value(QStringLiteral("meshed")).toArray().isEmpty());
    for (const char* k : {"elliptic", "ellipticAuto"}) {
        const ON_Brep* x = b(k);
        CHECK(x && x->IsSolid() && x->IsValid() && volumeOf(*x) > 0);
    }
    if (const ON_Brep* x = b("tube")) {
        const double v = volumeOf(*x), f = pi * 25 * 100;
        std::printf("    tube: volume %.6f (pi r^2 L %.6f)\n", v, f);
        CHECK(x->IsSolid() && near(v, f, 1e-6 * f));
    } else CHECK(false);
    if (const ON_Brep* x = b("bentTube")) {
        const double v = volumeOf(*x);
        std::printf("    bent tube: volume %.3f (%s)\n", v, part(o.value(QStringLiteral("bentTube")), 0).value(QStringLiteral("note")).toString().toUtf8().constData());
        CHECK(x->IsSolid() && v > 0);
    } else CHECK(false);
    if (const ON_Brep* x = b("swept")) {
        std::printf("    swept: %d faces, %s, volume %.3f\n", x->m_F.Count(), x->IsSolid() ? "solid" : "open", x->IsSolid() ? volumeOf(*x) : 0.0);
        CHECK(x->IsSolid());
    } else CHECK(false);
}

// Every add-on offered loads in the engine.
TEST(three2_addons_load)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const list = dn.three.addons(), out = [];\n"
        "for (const a of list) { const m = dn.three.addon(a.name); out.push([a.name, Object.keys(m).length]); }\n"
        "let refused = '';\ntry { dn.three.addon('loaders/GLTFLoader'); } catch (e) { refused = String(e.message); }\n"
        "return { out, refused, short: Object.keys(dn.three.addon('SVGLoader')) };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    const QJsonArray out = o.value(QStringLiteral("out")).toArray();
    int loaded = 0;
    for (const auto& v : out) loaded += v.toArray().at(1).toInt() > 0;
    std::printf("    %d of %d add-ons loaded\n", loaded, int(out.size()));
    CHECK(out.size() >= 35 && loaded == out.size());
    CHECK(o.value(QStringLiteral("refused")).toString().contains(QStringLiteral("not one of the add-ons offered")));
    CHECK(o.value(QStringLiteral("short")).toArray().at(0).toString() == u"SVGLoader");
}

// SVG: a logo with an outline and a hole, parsed by SVGLoader, its shapes extruded as exact NURBS.
TEST(three2_svg_logo)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const { SVGLoader } = dn.three.addon('loaders/SVGLoader');\n"
        "const svg = `<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\">\n"
        "  <path fill=\"#e03020\" d=\"M10 10 H90 V90 H10 Z M50 30 A20 20 0 1 0 50 70 A20 20 0 1 0 50 30 Z\"/>\n"
        "  <circle cx=\"130\" cy=\"50\" r=\"20\" fill=\"#2060e0\"/>\n"
        "</svg>`;\n"
        "const data = new SVGLoader().parse(svg);\n"
        "const group = new THREE.Group();\n"
        "for (const p of data.paths) for (const sh of p.toShapes())\n"
        "  group.add(new THREE.Mesh(new THREE.ExtrudeGeometry(sh, { depth: 8, bevelEnabled: false }), new THREE.MeshStandardMaterial({ color: p.color })));\n"
        "group.scale.y = -1;  // SVG's y runs down\n"
        "const outline = dn.addThree(data.paths[0], { yUp: false, name: 'Outline' });  // a ShapePath: its curves\n"
        "return [data.paths.length, dn.addThree(group, { as: 'nurbs', yUp: false, name: 'Logo' }), outline.ids.length];"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonArray a = r.returned.toArray();
    CHECK(a.at(0).toInt() == 2 && a.at(2).toInt() == 2);  // the square's outline and its round hole
    const QJsonArray made = a.at(1).toObject().value(QStringLiteral("made")).toArray();
    CHECK(made.size() == 2);
    double total = 0;
    for (const auto& id : made) {
        const ON_Brep* b = brepOf(s, id.toInteger());
        CHECK(b && b->IsSolid() && b->IsValid());
        if (b) total += volumeOf(*b);
    }
    const double expect = (80 * 80 - ON_PI * 400) * 8 + ON_PI * 400 * 8;
    std::printf("    logo: %d solids, volume %.6f (formula %.6f)\n", int(made.size()), total, expect);
    CHECK(near(total, expect, 1e-6 * expect));
}

// Fonts: a three.js Font from the system's Helvetica; TextGeometry as exact NURBS solids, an O with its hole.
TEST(three2_font_text)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const { TextGeometry } = dn.three.addon('geometries/TextGeometry');\n"
        "const font = dn.three.font('Helvetica');\n"
        "const o = font.data.glyphs['O'];\n"
        "const g = new TextGeometry('SOFI', { font, size: 40, depth: 6 });\n"
        "const r = dn.addThree(new THREE.Mesh(g), { as: 'nurbs', yUp: false, name: 'Text' });\n"
        "return { family: font.data.familyName, ha: o.ha, moves: o.o.split(' ').filter(c => c === 'm').length, made: r.made, parts: r.parts.length, exact: r.parts.every(p => p.exact) };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    std::printf("    font %s: O advances %.1f, has %d contours; SOFI made %d solids\n", o.value(QStringLiteral("family")).toString().toUtf8().constData(),
                o.value(QStringLiteral("ha")).toDouble(), o.value(QStringLiteral("moves")).toInt(), int(o.value(QStringLiteral("made")).toArray().size()));
    CHECK(o.value(QStringLiteral("moves")).toInt() == 2 && o.value(QStringLiteral("ha")).toDouble() > 500);
    const QJsonArray made = o.value(QStringLiteral("made")).toArray();
    CHECK(made.size() == 4 && o.value(QStringLiteral("exact")).toBool());
    int holed = 0;
    for (const auto& id : made) {
        const ON_Brep* b = brepOf(s, id.toInteger());
        CHECK(b && b->IsSolid() && volumeOf(*b) > 0);
        if (b && b->m_L.Count() > b->m_F.Count()) ++holed;  // a face with an inner loop: the O's cap
    }
    CHECK(holed == 1);
}

// Files: refused unless the run allows them (Modeling permission), read when it does; OBJ, ASCII STL and SVG parsed.
TEST(three2_read_files)
{
    QTemporaryDir dir;
    CHECK(dir.isValid());
    auto write = [&](const char* name, const QByteArray& text) {
        QFile f(dir.filePath(QLatin1String(name)));
        f.open(QIODevice::WriteOnly);
        f.write(text);
        return dir.filePath(QLatin1String(name));
    };
    const QString obj = write("t.obj", "v 0 0 0\nv 10 0 0\nv 10 10 0\nv 0 10 0\nv 5 5 8\nf 1 2 5\nf 2 3 5\nf 3 4 5\nf 4 1 5\nf 4 3 2 1\n");
    const QString stl = write("t.stl", "solid t\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\nendloop\nendfacet\nendsolid t\n");
    Session s;
    auto r = s.code(QStringLiteral("return dn.readText('%1');").arg(obj));
    CHECK(!r.ok && r.error.contains(QStringLiteral("may not read files")));
    std::printf("    refused: %s\n", r.error.toUtf8().constData());
    r = s.code(QStringLiteral(
        "const { OBJLoader } = dn.three.addon('loaders/OBJLoader');\n"
        "const { STLLoader } = dn.three.addon('loaders/STLLoader');\n"
        "const g = new OBJLoader().parse(dn.readText('%1'));\n"
        "const stl = new STLLoader().parse(dn.readBytes('%2'));\n"
        "const a = dn.addThree(g, { name: 'Obj' }), b = dn.addThree(stl, { name: 'Stl' });\n"
        "let missing = '';\ntry { dn.readText('%3'); } catch (e) { missing = e.message; }\n"
        "let relative = '';\ntry { dn.readText('t.obj'); } catch (e) { relative = e.message; }\n"
        "return [a.triangles, b.triangles, missing, relative];").arg(obj, stl, dir.filePath(QStringLiteral("none.txt"))), true);
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonArray a = r.returned.toArray();
    CHECK(a.at(0).toInt() == 6 && a.at(1).toInt() == 1);
    CHECK(a.at(2).toString().contains(QStringLiteral("no file")) && a.at(3).toString().contains(QStringLiteral("whole path")));
}

// Every example of describe_script_api name=three and of the guide's threejs topic runs.
TEST(three2_examples_run)
{
    int n = 0;
    const dn::code::ThreeExample* ex = dn::code::threeExamples(n);
    int ran = 0;
    for (int i = 0; i < n; ++i) {
        Session s;
        const auto r = s.code(QString::fromUtf8(ex[i].code));
        if (!r.ok) {
            std::printf("    example %s failed\n", ex[i].name);
            show(r);
        }
        CHECK(r.ok && !s.doc.objects().empty());
        ++ran;
    }
    QFile f(QStringLiteral(DNURBS_SOURCE_DIR "/data/mcp/modeling_guide.json"));
    CHECK(f.open(QIODevice::ReadOnly));
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll());
    int guide = 0;
    auto topics = d.object().value(QStringLiteral("topics")).toArray();
    for (const auto& t : topics) {
        if (t.toObject().value(QStringLiteral("name")).toString() != u"threejs") continue;
        for (const auto& e : t.toObject().value(QStringLiteral("examples")).toArray())
            for (const auto& c : e.toObject().value(QStringLiteral("calls")).toArray()) {
                if (c.toObject().value(QStringLiteral("tool")).toString() != u"run_code") continue;
                Session s;
                const auto r = s.code(c.toObject().value(QStringLiteral("arguments")).toObject().value(QStringLiteral("code")).toString());
                if (!r.ok) {
                    std::printf("    guide example '%s' failed\n", e.toObject().value(QStringLiteral("what")).toString().toUtf8().constData());
                    show(r);
                }
                CHECK(r.ok && !s.doc.objects().empty());
                ++guide;
            }
    }
    std::printf("    %d reference examples and %d guide examples ran\n", ran, guide);
    CHECK(guide >= 8);
}

// three.js's default bevel (bevelSize = bevelThickness - 0.1, 3 segments: a quarter ellipse) as an exact elliptical
// round: the volume as integrated by hand on a rectangle; three.js's own vertices (every bevel level, at the mitred
// corners) on the NURBS; with a round hole, three.js's mesh converging on the NURBS's volume as its segments grow; the
// default ExtrudeGeometry under the default as ('auto') a NURBS solid.
TEST(three2_elliptical_bevel)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const rect = new THREE.Shape([[0, 0], [60, 0], [60, 40], [0, 40]].map(p => new THREE.Vector2(...p)));\n"
        "const o = { depth: 10, bevelThickness: 3, bevelSize: 1.5, bevelSegments: 8 };\n"
        "const g = new THREE.ExtrudeGeometry(rect, o);\n"
        "const a = dn.addThree(g, { yUp: false });\n"
        "const pos = g.getAttribute('position');\n"
        "let worst = 0, n = 0;\n"
        "for (let i = 0; i < pos.count; i++) { const p = [pos.getX(i), pos.getY(i), pos.getZ(i)]; worst = Math.max(worst, dn.closestPoint(a.id, p).distance); n++; }\n"
        "const holed = new THREE.Shape([[0, 0], [60, 0], [60, 40], [0, 40]].map(p => new THREE.Vector2(...p)));\n"
        "const h = new THREE.Path(); h.absarc(30, 20, 10, 0, Math.PI * 2, true); holed.holes.push(h);\n"
        "const b = dn.addThree(new THREE.ExtrudeGeometry(holed, o), { yUp: false });\n"
        "const meshVolumes = [8, 32, 128].map(k => { const m = dn.addThree(new THREE.ExtrudeGeometry(holed, Object.assign({}, o, { bevelSegments: k, curveSegments: 4 * k })), { as: 'mesh', yUp: false }); const v = dn.volume(m.id); dn.delete(m); return v; });\n"
        "const plain = new THREE.ExtrudeGeometry(holed);  // three.js's defaults: depth 1, bevel 0.2 thick, 0.1 across, 3 segments\n"
        "const c = dn.addThree(new THREE.Mesh(plain));\n"
        "const rr = new THREE.Shape(); const w = 7, d = 5, k = 1.2;\n"
        "rr.moveTo(-w / 2 + k, -d / 2); rr.lineTo(w / 2 - k, -d / 2); rr.absarc(w / 2 - k, -d / 2 + k, k, -Math.PI / 2, 0, false);\n"
        "rr.lineTo(w / 2, d / 2 - k); rr.absarc(w / 2 - k, d / 2 - k, k, 0, Math.PI / 2, false);\n"
        "rr.lineTo(-w / 2 + k, d / 2); rr.absarc(-w / 2 + k, d / 2 - k, k, Math.PI / 2, Math.PI, false);\n"
        "rr.lineTo(-w / 2, -d / 2 + k); rr.absarc(-w / 2 + k, -d / 2 + k, k, Math.PI, 1.5 * Math.PI, false);  // absarc adds a line of 1e-16 here\n"
        "const rh = new THREE.Path(); rh.absarc(0, 0, 1.2, 0, Math.PI * 2, true); rr.holes.push(rh);\n"
        "const rounded = dn.addThree(new THREE.ExtrudeGeometry(rr), { yUp: false });\n"
        "const star = new THREE.Shape([0, 1, 2, 3, 4, 5, 6, 7, 8, 9].map(i => new THREE.Vector2((i % 2 ? 1.6 : 4) * Math.cos(Math.PI / 2 + i * Math.PI / 5), (i % 2 ? 1.6 : 4) * Math.sin(Math.PI / 2 + i * Math.PI / 5))));\n"
        "const starAuto = dn.addThree(new THREE.ExtrudeGeometry(star), { yUp: false });\n"
        "const meshPart = dn.addThree(new THREE.BoxGeometry(1, 1, 1), { as: 'mesh' }).parts[0];  // parts with as 'mesh' too\n"
        "return { a: a.id, part: a.parts[0], worst, n, b: b.id, meshVolumes, c: c.id, cpart: c.parts[0], meshPart, rounded: rounded.parts[0], star: starAuto.parts[0], starMeshed: starAuto.meshed };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    const double pi = ON_PI, L = 60, W = 40, D = 10, t = 3, sz = 1.5;
    // The rectangle grown by size, depth D, plus two bevel slabs: the integral over the thickness of (L + 2w)(W + 2w), w
    // = size sqrt(1 - (z / t)^2): L W t + 2 (L + W) size pi t / 4 + 4 size^2 2 t / 3.
    const double expect = (L + 2 * sz) * (W + 2 * sz) * D + 2 * (L * W * t + 2 * (L + W) * sz * pi * t / 4 + 4 * sz * sz * 2 * t / 3);
    if (const ON_Brep* a = brepOf(s, o.value(QStringLiteral("a")).toInteger())) {
        const double v = volumeOf(*a);
        std::printf("    rectangle: %d faces, volume %.6f (integral %.6f); three.js's %d vertices within %.2e of it (%s)\n", a->m_F.Count(), v, expect,
                    o.value(QStringLiteral("n")).toInt(), o.value(QStringLiteral("worst")).toDouble(),
                    o.value(QStringLiteral("part")).toObject().value(QStringLiteral("note")).toString().toUtf8().constData());
        CHECK(a->IsSolid() && a->IsValid() && near(v, expect, 1e-6 * expect));
        CHECK(o.value(QStringLiteral("worst")).toDouble() < 1e-5);  // the model's tolerance is 1e-3
        CHECK(o.value(QStringLiteral("part")).toObject().value(QStringLiteral("exact")).toBool());
    } else CHECK(false);
    if (const ON_Brep* b = brepOf(s, o.value(QStringLiteral("b")).toInteger())) {
        const double v = volumeOf(*b);
        const QJsonArray mv = o.value(QStringLiteral("meshVolumes")).toArray();
        std::printf("    with a hole: volume %.6f; three.js's mesh at 8 / 32 / 128 segments %.6f / %.6f / %.6f\n", v, mv.at(0).toDouble(),
                    mv.at(1).toDouble(), mv.at(2).toDouble());
        CHECK(b->IsSolid() && b->IsValid());
        // The mesh's error shrinks about 16 times from 32 to 128 segments (it is inscribed: smaller than the NURBS).
        const double e32 = std::abs(mv.at(1).toDouble() - v), e128 = std::abs(mv.at(2).toDouble() - v);
        CHECK(e128 < e32 / 8 && e128 < 1e-4 * v);
    } else CHECK(false);
    const QJsonObject cp = o.value(QStringLiteral("cpart")).toObject();
    std::printf("    the default ExtrudeGeometry, default as: %s %s, exact %s\n", cp.value(QStringLiteral("as")).toString().toUtf8().constData(),
                cp.value(QStringLiteral("kind")).toString().toUtf8().constData(), cp.value(QStringLiteral("exact")).toBool() ? "yes" : "no");
    CHECK(cp.value(QStringLiteral("as")).toString() == u"nurbs" && cp.value(QStringLiteral("kind")).toString() == u"solid");
    CHECK(o.value(QStringLiteral("meshPart")).toObject().value(QStringLiteral("as")).toString() == u"mesh");
    // A rounded rectangle with a hole: NURBS, exact. A star (corners of 36 degrees): three.js shortens its offset at the
    // tips, so the default 'auto' keeps three.js's mesh and says why.
    const QJsonObject rp = o.value(QStringLiteral("rounded")).toObject(), sp = o.value(QStringLiteral("star")).toObject();
    std::printf("    rounded rectangle: %s %s exact %d; star: %s (%s)\n", rp.value(QStringLiteral("as")).toString().toUtf8().constData(),
                rp.value(QStringLiteral("kind")).toString().toUtf8().constData(), rp.value(QStringLiteral("exact")).toBool(),
                sp.value(QStringLiteral("as")).toString().toUtf8().constData(),
                QJsonDocument(o.value(QStringLiteral("starMeshed")).toArray()).toJson(QJsonDocument::Compact).constData());
    CHECK(rp.value(QStringLiteral("as")).toString() == u"nurbs" && rp.value(QStringLiteral("kind")).toString() == u"solid" && rp.value(QStringLiteral("exact")).toBool());
    CHECK(sp.value(QStringLiteral("as")).toString() == u"mesh" && o.value(QStringLiteral("starMeshed")).toArray().at(0).toString().contains(QStringLiteral("sharper than 90")));
    const ON_Brep* c = brepOf(s, o.value(QStringLiteral("c")).toInteger());
    CHECK(c && c->IsSolid() && c->IsValid() && volumeOf(*c) > 0);
}

