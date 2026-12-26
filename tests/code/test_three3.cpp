// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Roadmap item 10 (the user, 2026-12-23: "出不了精确 NURBS 的曲面，就重建，不是非要一下转换格式"): three.js forms with no
// exact NURBS made again the way they are generated, and measured against three.js's own points: a torus knot as a
// circle swept along its curve, a ParametricGeometry as a surface through its function's u, v points, the polyhedra
// as flat faces joined, a capsule turned from its profile.
#include <QJsonArray>
#include <QJsonObject>

#include <chrono>
#include <cmath>
#include <cstdio>

#include "code/CodeEngine.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/PointDeviation.h"
#include "core/SolidOrientation.h"
#include "core/SurfaceTools.h"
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
    dn::code::RunResult code(const QString& text)
    {
        dn::code::RunOptions o;
        o.code = text;
        o.summary = QStringLiteral("three3 test");
        o.fullReturn = true;
        o.seconds = 120;
        return dn::code::runCode(host, o);
    }
    const ON_Brep* brep(qint64 id) const
    {
        const dn::Object* o = doc.find(dn::ObjectId(id));
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    const ON_Mesh* mesh(qint64 id) const
    {
        const dn::Object* o = doc.find(dn::ObjectId(id));
        return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    }
};

struct Timer {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    double ms() const { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
};
void show(const dn::code::RunResult& r) { std::printf("    -> %s\n", dn::code::runResultText(r).toUtf8().constData()); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
double volumeOf(const ON_Brep& b)
{
    const double v = dn::brepVolume(b).value;
    return dn::signedSolidVolume(b) < 0 ? -v : v;
}
QJsonObject part(const QJsonValue& r, int i = 0) { return r.toObject().value(QStringLiteral("parts")).toArray().at(i).toObject(); }
qint64 firstId(const QJsonValue& r) { return part(r).value(QStringLiteral("ids")).toArray().at(0).toInteger(); }
// The farthest a point of `pts` (flat x, y, z, already in the model's axes) lies from the polysurface's surfaces:
// the test's own search. Each surface is sampled 240 the long way by 64 and cut into 8 x 8 parts; Newton starts from
// the nearest sample of every part that comes within twice the samples' spacing of the nearest of all (a knot's tube
// winds past itself and a Klein bottle goes through itself: the nearest sample alone can be on the wrong sheet).
double farthestFrom(const ON_Brep& b, const QJsonArray& pts, int* counted = nullptr)
{
    struct Sample { ON_3dPoint at; double u, v; int part; };
    std::vector<Sample> samples;
    std::vector<const ON_Surface*> of;
    std::vector<double> spacing;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_Surface* s = b.m_F[f].SurfaceOf();
        if (!s) continue;
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        const bool uLong = s->SpanCount(0) >= s->SpanCount(1);
        const int nu = uLong ? 240 : 64, nv = uLong ? 64 : 240, base = int(of.size()) * 64;
        const size_t first = samples.size();
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                const double u = du.ParameterAt((i + 0.5) / nu), v = dv.ParameterAt((j + 0.5) / nv);
                samples.push_back({s->PointAt(u, v), u, v, base + (i * 8 / nu) * 8 + j * 8 / nv});
            }
        double gap = 0;
        for (int i = 0; i + 1 < nu; ++i) gap = std::max(gap, samples[first + size_t(i) * nv].at.DistanceTo(samples[first + size_t(i + 1) * nv].at));
        for (int j = 0; j + 1 < nv; ++j) gap = std::max(gap, samples[first + size_t(j)].at.DistanceTo(samples[first + size_t(j + 1)].at));
        of.push_back(s);
        spacing.push_back(gap);
    }
    double worst = 0;
    int n = 0;
    std::vector<double> nearD(of.size() * 64);
    std::vector<size_t> nearAt(of.size() * 64);
    for (int i = 0; i + 2 < pts.size() && !samples.empty(); i += 3) {
        const ON_3dPoint p(pts[i].toDouble(), pts[i + 1].toDouble(), pts[i + 2].toDouble());
        std::fill(nearD.begin(), nearD.end(), 1e300);
        double best = 1e300;
        for (size_t k = 0; k < samples.size(); ++k) {
            const double d = samples[k].at.DistanceTo(p);
            if (d < nearD[size_t(samples[k].part)]) nearD[size_t(samples[k].part)] = d, nearAt[size_t(samples[k].part)] = k;
            best = std::min(best, d);
        }
        double nearest = 1e300;
        for (size_t part = 0; part < nearD.size(); ++part) {
            if (nearD[part] > best + 2 * spacing[part / 64]) continue;
            double u = samples[nearAt[part]].u, v = samples[nearAt[part]].v;
            nearest = std::min(nearest, dn::nearestOnSurfaceNear(*of[part / 64], p, u, v));
        }
        worst = std::max(worst, nearest);
        ++n;
    }
    if (counted) *counted = n;
    return worst;
}
// three.js's vertices in the model's axes ((x, y, z) -> (x, -z, y)), as the script's lines.
const char* kVerts =
    "const verts = g => { const p = g.getAttribute('position'), out = []; for (let i = 0; i < p.count; i++) out.push(p.getX(i), -p.getZ(i), p.getY(i)); return out; };\n";

}  // namespace

// A torus knot: a closed solid, a circle swept along the knot's curve; every vertex three.js made lies on it within the
// model's tolerance, so the default as ('auto') makes it too; its volume is the circle's area times the curve's length.
TEST(three3_torus_knot_swept)
{
    Session s;
    Timer sw;
    auto r = s.code(QString::fromLatin1(kVerts) + QStringLiteral(
        "const g = new THREE.TorusKnotGeometry(40, 12, 160, 20, 2, 3);\n"
        "const a = dn.addThree(new THREE.Mesh(g), { name: 'knot' });\n"            // the default: auto
        "const b = dn.addThree(new THREE.Mesh(new THREE.TorusKnotGeometry(40, 12, 160, 20, 2, 3)), { as: 'nurbs' });\n"
        "let len = 0, last = null; const n = 200000;\n"                             // the curve's length, by many chords
        "for (let i = 0; i <= n; i++) { const u = i / n * 2 * 2 * Math.PI, cs = Math.cos(3 / 2 * u);\n"
        "  const p = [40 * (2 + cs) * 0.5 * Math.cos(u), 40 * (2 + cs) * Math.sin(u) * 0.5, 40 * Math.sin(3 / 2 * u) * 0.5];\n"
        "  if (last) len += Math.hypot(p[0] - last[0], p[1] - last[1], p[2] - last[2]); last = p; }\n"
        "return { a, b, verts: verts(g), len };"));
    const double ms = sw.ms();
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    const QJsonObject pa = part(o.value(QStringLiteral("a")));
    for (const auto& m : o.value(QStringLiteral("a")).toObject().value(QStringLiteral("meshed")).toArray()) std::printf("    meshed: %s\n", m.toString().toUtf8().constData());
    CHECK(pa.value(QStringLiteral("as")).toString() == u"nurbs" && pa.value(QStringLiteral("kind")).toString() == u"solid");
    CHECK(pa.value(QStringLiteral("rebuilt")).toBool() && !pa.value(QStringLiteral("exact")).toBool(true));
    CHECK(o.value(QStringLiteral("a")).toObject().value(QStringLiteral("meshed")).toArray().isEmpty());
    const double said = pa.value(QStringLiteral("deviation")).toDouble(-1);
    const ON_Brep* b = s.brep(firstId(o.value(QStringLiteral("a"))));
    CHECK(b != nullptr);
    if (!b) return;
    int counted = 0;
    const double worst = farthestFrom(*b, o.value(QStringLiteral("verts")).toArray(), &counted);
    const double volume = volumeOf(*b), formula = ON_PI * 144 * o.value(QStringLiteral("len")).toDouble();
    std::printf("    knot: %d faces, said %.2e off (400 vertices), all %d vertices %.2e off; volume %.3f, circle x length %.3f; both made in %.0f ms\n",
                b->m_F.Count(), said, counted, worst, volume, formula, ms);
    std::printf("    note: %s\n", pa.value(QStringLiteral("note")).toString().toUtf8().constData());
    CHECK(b->IsValid() && b->IsSolid());
    CHECK(said >= 0 && said <= 1e-3);    // the model's tolerance
    CHECK(counted > 3000 && worst <= 1e-3);
    CHECK(near(volume, formula, 2e-4 * formula));
    CHECK(pa.value(QStringLiteral("note")).toString().contains(QStringLiteral("swept along the knot's curve")));
    // as: 'nurbs' the same; as: 'mesh' still three.js's mesh.
    CHECK(part(o.value(QStringLiteral("b"))).value(QStringLiteral("as")).toString() == u"nurbs");
    auto m = s.code(QStringLiteral("return dn.addThree(new THREE.Mesh(new THREE.TorusKnotGeometry(40, 12, 160, 20, 2, 3)), { as: 'mesh' });"));
    CHECK(m.ok && part(m.returned).value(QStringLiteral("as")).toString() == u"mesh");
}

// A knot whose curve runs over itself (p and q with a common factor) stays a mesh and says why; one in an object
// stretched unevenly and moved is still made, measured in the model's units.
TEST(three3_torus_knot_cases)
{
    Session s;
    auto r = s.code(QString::fromLatin1(kVerts) + QStringLiteral(
        "const twice = dn.addThree(new THREE.Mesh(new THREE.TorusKnotGeometry(40, 5, 128, 12, 4, 2)), { as: 'nurbs' });\n"
        "const g = new THREE.TorusKnotGeometry(20, 4, 200, 16, 3, 5);\n"
        "const m = new THREE.Mesh(g); m.position.set(100, 0, 0); m.scale.set(2, 1, 1); m.rotation.y = 0.4; m.updateMatrixWorld(true);\n"
        "const w = g.clone().applyMatrix4(m.matrixWorld);\n"
        "const stretched = dn.addThree(m, { as: 'nurbs' });\n"
        "return { twice, stretched, verts: verts(w) };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    const QJsonObject twice = o.value(QStringLiteral("twice")).toObject();
    CHECK(part(twice).value(QStringLiteral("as")).toString() == u"mesh");
    CHECK(twice.value(QStringLiteral("meshed")).toArray().size() == 1 &&
          twice.value(QStringLiteral("meshed")).toArray().at(0).toString().contains(QStringLiteral("common factor")));
    const QJsonObject ps = part(o.value(QStringLiteral("stretched")));
    CHECK(ps.value(QStringLiteral("as")).toString() == u"nurbs");
    const ON_Brep* b = s.brep(firstId(o.value(QStringLiteral("stretched"))));
    CHECK(b != nullptr);
    if (!b) return;
    int counted = 0;
    const double worst = farthestFrom(*b, o.value(QStringLiteral("verts")).toArray(), &counted);
    std::printf("    stretched knot (3, 5): said %.2e off, all %d vertices %.2e off; %s\n", ps.value(QStringLiteral("deviation")).toDouble(-1), counted, worst,
                b->IsSolid() ? "solid" : "open");
    CHECK(b->IsValid() && b->IsSolid());
    CHECK(worst <= 2e-3 && near(ps.value(QStringLiteral("deviation")).toDouble(-1), worst, 2e-3));
}

// A ParametricGeometry: a surface through its function's points, as few as keep it within tolerance of the function's
// other points; a flat function is not made heavy; a ball's two poles and its seam are found; a Klein bottle closes.
TEST(three3_parametric_through_points)
{
    Session s;
    Timer sw;
    auto r = s.code(QStringLiteral(
        "const { ParametricGeometry } = dn.three.addon('geometries/ParametricGeometry');\n"
        "const { klein } = dn.three.addon('geometries/ParametricFunctions');\n"
        "const flat = (u, v, t) => t.set(100 * u, 0, 60 * v);\n"
        "const wave = (u, v, t) => t.set(100 * u, 8 * Math.sin(2 * Math.PI * u) * Math.cos(Math.PI * v), 60 * v);\n"
        "const ball = (u, v, t) => t.setFromSphericalCoords(20, Math.PI * v, 2 * Math.PI * u);\n"
        "const tube = (u, v, t) => t.set(15 * Math.cos(2 * Math.PI * u), 80 * v, 15 * Math.sin(2 * Math.PI * u));\n"
        "const add = (f, a, b, o) => dn.addThree(new THREE.Mesh(new ParametricGeometry(f, a, b)), o || {});\n"
        "const sample = (f, n) => { const out = [], q = new THREE.Vector3(); for (let i = 0; i <= n; i++) for (let j = 0; j <= n; j++) {\n"
        "  f((i + 0.37) / (n + 1), (j + 0.61) / (n + 1), q); out.push(q.x, -q.z, q.y); } return out; };\n"
        "return { flat: add(flat, 8, 8), wave: add(wave, 20, 10), ball: add(ball, 24, 12), tube: add(tube, 24, 4), klein: add(klein, 60, 30, { as: 'nurbs' }),\n"
        "  kleinAuto: add(klein, 60, 30),\n"
        "  pts: { wave: sample(wave, 40), ball: sample(ball, 40), tube: sample(tube, 40), klein: sample(klein, 40), flat: sample(flat, 20) } };"));
    const double ms = sw.ms();
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject(), pts = o.value(QStringLiteral("pts")).toObject();
    std::printf("    five parametric forms made in %.0f ms\n", ms);
    auto look = [&](const char* k, double within) -> const ON_Brep* {
        const QJsonObject p = part(o.value(QLatin1String(k)));
        const ON_Brep* b = s.brep(firstId(o.value(QLatin1String(k))));
        for (const auto& m : o.value(QLatin1String(k)).toObject().value(QStringLiteral("meshed")).toArray()) std::printf("    %s meshed: %s\n", k, m.toString().toUtf8().constData());
        CHECK(p.value(QStringLiteral("as")).toString() == u"nurbs" && b != nullptr);
        if (!b) return nullptr;
        const ON_Surface* srf = b->m_F.Count() ? b->m_F[0].SurfaceOf() : nullptr;
        const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(srf);
        int counted = 0;
        const double worst = farthestFrom(*b, pts.value(QLatin1String(k)).toArray(), &counted);
        std::printf("    %-6s %d x %d control points, said %.2e off, %d other points of the function %.2e off; %s\n", k, ns ? ns->CVCount(0) : 0, ns ? ns->CVCount(1) : 0,
                    p.value(QStringLiteral("deviation")).toDouble(-1), counted, worst, p.value(QStringLiteral("note")).toString().toUtf8().constData());
        CHECK(b->IsValid() && b->m_F.Count() == 1);
        CHECK(p.value(QStringLiteral("rebuilt")).toBool());
        CHECK(counted > 400 && worst <= within);
        return b;
    };
    // A plane: the coarsest grid is enough (9 points each way of the 33 given).
    if (const ON_Brep* b = look("flat", 1e-9)) {
        const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf());
        CHECK(ns && ns->CVCount(0) <= 9 && ns->CVCount(1) <= 9);
        CHECK(near(dn::brepArea(*b).value, 6000, 1e-6));
    }
    look("wave", 1e-3);
    // The ball: poles at both ends of v, a seam along u; a closed solid of the sphere's volume within the tolerance's reach.
    if (const ON_Brep* b = look("ball", 1e-3)) {
        const double v = volumeOf(*b), f = 4.0 / 3 * ON_PI * 8000;
        std::printf("    ball: %s, volume %.4f (sphere %.4f)\n", b->IsSolid() ? "solid" : "open", v, f);
        CHECK(b->IsSolid());
        CHECK(near(v, f, 1e-4 * f));
    }
    // The tube closes along u and is open along v: smooth across its seam (the normals on both sides agree).
    if (const ON_Brep* b = look("tube", 1e-3)) {
        const ON_Surface* srf = b->m_F[0].SurfaceOf();
        CHECK(srf->IsClosed(0) && !srf->IsClosed(1));
        const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
        double worst = 0;
        for (int j = 1; j < 8; ++j) {
            const double v = dv.ParameterAt(j / 8.0);
            const ON_3dVector a = srf->NormalAt(du.Min(), v), c = srf->NormalAt(du.Max(), v);
            worst = std::max(worst, std::acos(std::clamp(a * c, -1.0, 1.0)) * 180 / ON_PI);
        }
        std::printf("    tube: the normals across the seam differ by %.2e degrees at most\n", worst);
        CHECK(worst < 0.01);
    }
    // three.js's Klein bottle has a crease (its function is two formulas that meet with a turn): no smooth surface
    // follows it within the tolerance. as: 'nurbs' makes the surface and says how far off it is (no less than the
    // test finds at its own points); the default keeps three.js's mesh and says why.
    if (look("klein", 0.05)) {
        const QJsonObject p = part(o.value(QStringLiteral("klein")));
        int counted = 0;
        const double mine = farthestFrom(*s.brep(firstId(o.value(QStringLiteral("klein")))), pts.value(QStringLiteral("klein")).toArray(), &counted);
        const double said = p.value(QStringLiteral("deviation")).toDouble(-1);
        CHECK(said > 1e-3 && said >= 0.8 * mine);
    }
    const QJsonObject ka = o.value(QStringLiteral("kleinAuto")).toObject();
    CHECK(part(ka).value(QStringLiteral("as")).toString() == u"mesh" && ka.value(QStringLiteral("meshed")).toArray().size() == 1);
}

// A function too lively for its own tolerance: as: 'auto' keeps three.js's mesh and says how far the rebuild is off;
// as: 'nurbs' makes it and gives the measure.
TEST(three3_parametric_out_of_tolerance)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const { ParametricGeometry } = dn.three.addon('geometries/ParametricGeometry');\n"
        "const rough = (u, v, t) => t.set(100 * u, 3 * Math.sin(90 * Math.PI * u) * Math.sin(70 * Math.PI * v), 60 * v);\n"
        "const a = dn.addThree(new THREE.Mesh(new ParametricGeometry(rough, 8, 8)));\n"
        "const b = dn.addThree(new THREE.Mesh(new ParametricGeometry(rough, 8, 8)), { as: 'nurbs' });\n"
        "return { a, b };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    const QJsonObject a = o.value(QStringLiteral("a")).toObject();
    CHECK(part(a).value(QStringLiteral("as")).toString() == u"mesh");
    const QString why = a.value(QStringLiteral("meshed")).toArray().at(0).toString();
    std::printf("    auto: %s\n", why.toUtf8().constData());
    CHECK(why.contains(QStringLiteral("farther from the three.js form than the model's tolerance")) && why.contains(QStringLiteral("as: 'nurbs'")));
    const QJsonObject pb = part(o.value(QStringLiteral("b")));
    std::printf("    nurbs: deviation %.3g\n", pb.value(QStringLiteral("deviation")).toDouble(-1));
    CHECK(pb.value(QStringLiteral("as")).toString() == u"nurbs" && pb.value(QStringLiteral("deviation")).toDouble(-1) > 1e-3);
}

// The polyhedra: flat faces joined into closed solids (a dodecahedron's three triangles a pentagon made one face),
// exact, so the default as makes them; one made finer is a ball of small faces: 'auto' keeps the mesh, 'nurbs' makes it.
TEST(three3_polyhedra_flat_faces)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const add = (g, o) => dn.addThree(new THREE.Mesh(g), o || {});\n"
        "return { tetra: add(new THREE.TetrahedronGeometry(10)), octa: add(new THREE.OctahedronGeometry(10)),\n"
        "  dodeca: add(new THREE.DodecahedronGeometry(10)), icosa: add(new THREE.IcosahedronGeometry(10)),\n"
        "  fineAuto: add(new THREE.IcosahedronGeometry(10, 2)), fine: add(new THREE.IcosahedronGeometry(10, 2), { as: 'nurbs' }) };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    const double r3 = 1000, s5 = std::sqrt(5.0);
    const double aI = 4 * 10 / std::sqrt(10 + 2 * s5), aD = 4 * 10 / (std::sqrt(3.0) * (1 + s5));
    struct Row { const char* key; int faces; double volume; };
    for (const Row& row : {Row{"tetra", 4, 8 * std::sqrt(3.0) / 27 * r3}, Row{"octa", 8, 4.0 / 3 * r3},
                           Row{"dodeca", 12, (15 + 7 * s5) / 4 * aD * aD * aD}, Row{"icosa", 20, 5 * (3 + s5) / 12 * aI * aI * aI}}) {
        const QJsonObject p = part(o.value(QLatin1String(row.key)));
        const ON_Brep* b = s.brep(firstId(o.value(QLatin1String(row.key))));
        CHECK(p.value(QStringLiteral("as")).toString() == u"nurbs" && p.value(QStringLiteral("exact")).toBool() && b != nullptr);
        if (!b) continue;
        const double v = volumeOf(*b);
        std::printf("    %-7s %d faces, %s, volume %.6f (formula %.6f)\n", row.key, b->m_F.Count(), b->IsSolid() ? "solid" : "open", v, row.volume);
        CHECK(b->IsValid() && b->IsSolid() && b->m_F.Count() == row.faces);
        CHECK(near(v, row.volume, 1e-6 * row.volume));
    }
    CHECK(part(o.value(QStringLiteral("fineAuto"))).value(QStringLiteral("as")).toString() == u"mesh");
    const ON_Brep* fine = s.brep(firstId(o.value(QStringLiteral("fine"))));
    CHECK(fine != nullptr);
    if (fine) {
        std::printf("    icosahedron, detail 2: %d faces, %s\n", fine->m_F.Count(), fine->IsSolid() ? "solid" : "open");
        CHECK(fine->IsValid() && fine->IsSolid() && fine->m_F.Count() == 180);
    }
}

// A capsule: half a circle, a line and half a circle turned round the axis: exact.
TEST(three3_capsule_exact)
{
    Session s;
    auto r = s.code(QStringLiteral("return dn.addThree(new THREE.Mesh(new THREE.CapsuleGeometry(6, 20, 8, 16)));"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject p = part(r.returned);
    const ON_Brep* b = s.brep(firstId(r.returned));
    CHECK(p.value(QStringLiteral("as")).toString() == u"nurbs" && p.value(QStringLiteral("exact")).toBool() && b != nullptr);
    if (!b) return;
    const double v = volumeOf(*b), f = ON_PI * 36 * 20 + 4.0 / 3 * ON_PI * 216;
    const ON_BoundingBox bb = b->BoundingBox();
    std::printf("    capsule: %s, volume %.6f (formula %.6f), z %.3f to %.3f\n", b->IsSolid() ? "solid" : "open", v, f, bb.m_min.z, bb.m_max.z);
    CHECK(b->IsValid() && b->IsSolid());
    CHECK(near(v, f, 1e-6 * f));
    CHECK(near(bb.m_min.z, -16, 1e-9) && near(bb.m_max.z, 16, 1e-9) && near(bb.m_max.x, 6, 1e-9));
}

// A mesh with no way of generating it left to follow (a ball whose vertices were moved by hand): dn.rebuildMesh makes
// quads of its triangles, a SubD of those fitted back onto the mesh, and the SubD's NURBS: a closed solid about as
// large as the mesh, with how far the mesh's vertices lie from it; the fit brings it nearer than the quads alone.
TEST(three3_rebuild_mesh_from_triangles)
{
    Session s;
    Timer sw;
    auto r = s.code(QStringLiteral(
        "const g = new THREE.SphereGeometry(20, 48, 32); const p = g.getAttribute('position');\n"
        "for (let i = 0; i < p.count; i++) { const y = p.getY(i); p.setX(i, p.getX(i) * (1 + 0.3 * Math.sin(y / 6))); }\n"
        "const a = dn.addThree(new THREE.Mesh(g), { as: 'mesh' });\n"
        "const loose = dn.rebuildMesh(a.id, { quads: 300, keep: true, fit: false });\n"
        "const sub = dn.rebuildMesh(a.id, { quads: 300, keep: true, as: 'subd' });\n"
        "const t0 = Date.now();\n"
        "const b = dn.rebuildMesh(a.id, { quads: 300 });\n"
        "let refused = ''; try { dn.rebuildMesh(b.id); } catch (e) { refused = String(e.message); }\n"
        "return { a, loose, sub, b, refused, ms: Date.now() - t0, kinds: [dn.get(sub.id).kind, dn.get(b.id).kind], left: dn.objects().map(o => o.id) };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject(), b = o.value(QStringLiteral("b")).toObject();
    const double fitted = b.value(QStringLiteral("deviation")).toDouble(-1), loose = o.value(QStringLiteral("loose")).toObject().value(QStringLiteral("deviation")).toDouble(-1);
    const ON_Brep* made = s.brep(b.value(QStringLiteral("id")).toInteger());
    CHECK(made != nullptr);
    if (!made) return;
    std::printf("    300 quads: %d faces, %s; the mesh's vertices within %.3f of it (%.3f without the fit; the ball's radius 20); %d ms of %.0f\n", made->m_F.Count(),
                made->IsSolid() ? "solid" : "open", fitted, loose, o.value(QStringLiteral("ms")).toInt(), sw.ms());
    CHECK(made->IsValid() && made->IsSolid());
    CHECK(fitted > 0 && fitted < 0.4 && loose > 2 * fitted);
    // The ball's own volume, from its triangles as three.js made them (stretched along x by 1 + 0.3 sin(y / 6)).
    const ON_Mesh* none = s.mesh(o.value(QStringLiteral("a")).toObject().value(QStringLiteral("id")).toInteger());
    CHECK(none == nullptr);                                                   // the mesh is replaced (keep not given)
    CHECK(b.value(QStringLiteral("removed")).toArray().size() == 1);
    const double v = volumeOf(*made);
    std::printf("    volume %.1f\n", v);
    CHECK(v > 30000 && v < 36000);                                            // a ball of radius 20: 33510, stretched a little
    const QJsonObject part = b.value(QStringLiteral("parts")).toArray().at(0).toObject();
    CHECK(part.value(QStringLiteral("quads")).toInt() == 300 && part.value(QStringLiteral("checked")).toInt() > 1000);
    CHECK(o.value(QStringLiteral("kinds")).toArray().at(0).toString().contains(QStringLiteral("subd"), Qt::CaseInsensitive));
    CHECK(o.value(QStringLiteral("refused")).toString().contains(QStringLiteral("not a mesh")));
    CHECK(o.value(QStringLiteral("left")).toArray().size() == 3);             // without the fit, the SubD, the solid
}

// as: 'rebuild' in dn.addThree: what has an exact form or a way of generating it is made as before; only the mesh
// with neither goes by its triangles, and says so.
TEST(three3_add_three_rebuild)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const group = new THREE.Group();\n"
        "const box = new THREE.Mesh(new THREE.BoxGeometry(10, 10, 10)); box.name = 'box'; group.add(box);\n"
        "const knot = new THREE.Mesh(new THREE.TorusKnotGeometry(10, 3, 100, 12, 2, 3)); knot.name = 'knot'; knot.position.x = 40; group.add(knot);\n"
        "const g = new THREE.SphereGeometry(8, 32, 24), p = g.getAttribute('position');\n"
        "for (let i = 0; i < p.count; i++) p.setY(i, p.getY(i) * (1 + 0.02 * p.getX(i)));\n"
        "const blob = new THREE.Mesh(g); blob.name = 'blob'; blob.position.x = -40; group.add(blob);\n"
        "const made = dn.addThree(group, { as: 'rebuild', quads: 200 });\n"
        "const plain = dn.addThree(blob, { as: 'nurbs' });\n"
        "return { made, plain };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject made = r.returned.toObject().value(QStringLiteral("made")).toObject();
    const QJsonArray parts = made.value(QStringLiteral("parts")).toArray();
    CHECK(parts.size() == 3);
    int fromTriangles = 0;
    for (const QJsonValue v : parts) {
        const QJsonObject p = v.toObject();
        std::printf("    %-5s as %s%s%s: %s\n", p.value(QStringLiteral("name")).toString().toUtf8().constData(), p.value(QStringLiteral("as")).toString().toUtf8().constData(),
                    p.value(QStringLiteral("rebuilt")).toBool() ? ", rebuilt" : "", p.contains(QStringLiteral("deviation")) ? QStringLiteral(", %1 off").arg(p.value(QStringLiteral("deviation")).toDouble(), 0, 'g', 3).toUtf8().constData() : "",
                    p.value(QStringLiteral("note")).toString().left(150).toUtf8().constData());
        CHECK(p.value(QStringLiteral("as")).toString() == u"nurbs");
        const ON_Brep* b = s.brep(p.value(QStringLiteral("ids")).toArray().at(0).toInteger());
        CHECK(b && b->IsValid() && b->IsSolid());
        if (p.value(QStringLiteral("name")).toString() == u"blob") {
            ++fromTriangles;
            CHECK(p.value(QStringLiteral("rebuilt")).toBool() && p.value(QStringLiteral("note")).toString().contains(QStringLiteral("from its triangles")));
            CHECK(p.value(QStringLiteral("deviation")).toDouble(-1) > 0 && p.value(QStringLiteral("deviation")).toDouble(-1) < 0.3);
            if (b) CHECK(b->BoundingBox().Center().DistanceTo(ON_3dPoint(-40, 0, 0)) < 1.5);
        }
        if (p.value(QStringLiteral("name")).toString() == u"box") CHECK(p.value(QStringLiteral("exact")).toBool() && !p.contains(QStringLiteral("rebuilt")));
    }
    CHECK(fromTriangles == 1);
    CHECK(made.value(QStringLiteral("meshed")).toArray().isEmpty());
    CHECK(made.value(QStringLiteral("fromTriangles")).toArray().size() == 1);
    std::printf("    why from triangles: %s\n", made.value(QStringLiteral("fromTriangles")).toArray().at(0).toString().toUtf8().constData());
    // as: 'nurbs' leaves the same blob a mesh and says why.
    const QJsonObject plain = r.returned.toObject().value(QStringLiteral("plain")).toObject();
    CHECK(part(plain).value(QStringLiteral("as")).toString() == u"mesh" && plain.value(QStringLiteral("meshed")).toArray().size() == 1);
    std::printf("    as 'nurbs': %s\n", plain.value(QStringLiteral("meshed")).toArray().at(0).toString().toUtf8().constData());
}

// Vertices moved by hand are seen however the script moved them (setX with or without needsUpdate, numbers written into
// the array), and a geometry only moved, turned, copied or cloned is still made exactly.
TEST(three3_edited_vertices_seen)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const as = g => { const r = dn.addThree(new THREE.Mesh(g), { as: 'nurbs' }); return [r.parts[0].as, r.meshed.length ? r.meshed[0] : '']; };\n"
        "const a = new THREE.SphereGeometry(10, 24, 16); a.getAttribute('position').setX(5, 30);\n"
        "const b = new THREE.SphereGeometry(10, 24, 16); b.getAttribute('position').array[7] += 4;\n"
        "const c = new THREE.SphereGeometry(10, 24, 16); c.getAttribute('position').setY(3, 1); c.getAttribute('position').needsUpdate = true;\n"
        "const d = new THREE.SphereGeometry(10, 24, 16); d.translate(5, 0, 0); d.rotateX(0.3); d.scale(1, 2, 1);\n"
        "const e = new THREE.SphereGeometry(10, 24, 16).clone(); const f = new THREE.BufferGeometry().copy(new THREE.BoxGeometry(4, 5, 6));\n"
        "const g = b.clone(); const h = new THREE.SphereGeometry(10, 24, 16); h.getAttribute('position').setZ(9, 20); h.translate(1, 0, 0);\n"
        "const { RoundedBoxGeometry } = dn.three.addon('geometries/RoundedBoxGeometry');\n"
        "return { a: as(a), b: as(b), c: as(c), d: as(d), e: as(e), f: as(f), g: as(g), h: as(h), i: as(new RoundedBoxGeometry(10, 10, 10, 4, 2)), j: as(new THREE.TorusKnotGeometry(10, 3, 64, 8)) };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    for (const char* k : {"a", "b", "c", "g", "h"}) {
        const QJsonArray v = o.value(QLatin1String(k)).toArray();
        CHECK(v.at(0).toString() == u"mesh" && v.at(1).toString().contains(QStringLiteral("vertices were changed")));
    }
    for (const char* k : {"d", "e", "i", "j"}) CHECK(o.value(QLatin1String(k)).toArray().at(0).toString() == u"nurbs");
    // A plain BufferGeometry copied from a box has no parameters to read: a mesh, but not for changed vertices.
    CHECK(o.value(QStringLiteral("f")).toArray().at(0).toString() == u"mesh" && !o.value(QStringLiteral("f")).toArray().at(1).toString().contains(QStringLiteral("vertices were changed")));
}

// How heavy the rebuilt forms are: their control points. THREE3_DUMP=<file.3dm> also writes them out, to turn them in a
// window (Sophicfire --bench-orbit 300 <file>).
TEST(three3_weight)
{
    Session s;
    auto r = s.code(QStringLiteral(
        "const { ParametricGeometry } = dn.three.addon('geometries/ParametricGeometry');\n"
        "const { klein } = dn.three.addon('geometries/ParametricFunctions');\n"
        "const at = (g, x) => { const m = new THREE.Mesh(g); m.position.x = x; return m; };\n"
        "const wave = (u, v, t) => t.set(100 * u, 8 * Math.sin(2 * Math.PI * u) * Math.cos(Math.PI * v), 60 * v);\n"
        "const kg = new ParametricGeometry(klein, 60, 30); kg.scale(4, 4, 4);\n"
        "const blob = new THREE.SphereGeometry(20, 48, 32), p = blob.getAttribute('position');\n"
        "for (let i = 0; i < p.count; i++) p.setX(i, p.getX(i) * (1 + 0.3 * Math.sin(p.getY(i) / 6)));\n"
        "return { knot: dn.addThree(at(new THREE.TorusKnotGeometry(40, 12, 160, 20, 2, 3), 0)).id,\n"
        "  knot35: dn.addThree(at(new THREE.TorusKnotGeometry(40, 6, 300, 16, 3, 5), 150)).id,\n"
        "  wave: dn.addThree(at(new ParametricGeometry(wave, 20, 10), 250)).id,\n"
        "  klein: dn.addThree(at(kg, 450), { as: 'nurbs' }).id,\n"
        "  blob: dn.addThree(at(blob, 600), { as: 'rebuild' }).id };"));
    if (!r.ok) show(r);
    CHECK(r.ok);
    const QJsonObject o = r.returned.toObject();
    int total = 0;
    for (const QString& k : o.keys()) {
        const ON_Brep* b = s.brep(o.value(k).toInteger());
        CHECK(b != nullptr);
        if (!b) continue;
        int cvs = 0;
        for (int f = 0; f < b->m_F.Count(); ++f)
            if (const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(b->m_F[f].SurfaceOf())) cvs += ns->CVCount();
        const ON_NurbsSurface* first = ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf());
        std::printf("    %-7s %d faces, %d control points%s\n", k.toUtf8().constData(), b->m_F.Count(), cvs,
                    b->m_F.Count() == 1 && first ? QStringLiteral(" (%1 x %2)").arg(first->CVCount(0)).arg(first->CVCount(1)).toUtf8().constData() : "");
        total += cvs;
        CHECK(cvs > 0 && cvs < 40000);
    }
    std::printf("    %d control points in all\n", total);
    const QByteArray dump = qgetenv("THREE3_DUMP");
    if (!dump.isEmpty()) {
        std::string why;
        CHECK(dn::write3dm(s.doc, dump.toStdString(), &why));
        std::printf("    written: %s %s\n", dump.constData(), why.c_str());
    }
}
