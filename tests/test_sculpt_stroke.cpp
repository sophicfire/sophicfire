// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptStroke (docs/commands/sculpt_ai.md, card SCULPT-AI-A, section 2.4): one test per acceptance row.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/PointsFromObjects.h"
#include "core/PrimitiveShape.h"
#include "core/Sculpt.h"
#include "core/SculptStroke.h"
#include "core/SubD.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::rememberedSculpt() = dn::SculptSettings{};
    }
    // A whole line as the command line and run_command take it (its options given, then Enter), or single words.
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) {
            if (std::string(w).find(' ') != std::string::npos) player.playTyped(w);
            else run.typed(w);
        }
    }
    const ON_Geometry* geometry(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
};

// A closed slab: its top a grid of n x n quads at z = 0 over [-half, half]^2, its bottom the same at z = -thick, and
// the sides between their rims.
ON_Mesh slab(double half, int n, double thick)
{
    ON_Mesh m;
    const int row = n + 1;
    for (int layer = 0; layer < 2; ++layer)
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) m.SetVertex(m.VertexCount(), P(-half + 2 * half * i / n, -half + 2 * half * j / n, layer ? -thick : 0));
    auto at = [&](int layer, int i, int j) { return layer * row * row + i + j * row; };
    auto quad = [&](int a, int b, int c, int d) {
        ON_MeshFace f;
        f.vi[0] = a, f.vi[1] = b, f.vi[2] = c, f.vi[3] = d;
        m.m_F.Append(f);
    };
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            quad(at(0, i, j), at(0, i + 1, j), at(0, i + 1, j + 1), at(0, i, j + 1));
            quad(at(1, i, j), at(1, i, j + 1), at(1, i + 1, j + 1), at(1, i + 1, j));
        }
    for (int i = 0; i < n; ++i) {
        quad(at(0, i + 1, 0), at(0, i, 0), at(1, i, 0), at(1, i + 1, 0));
        quad(at(0, i, n), at(0, i + 1, n), at(1, i + 1, n), at(1, i, n));
        quad(at(0, 0, i), at(0, 0, i + 1), at(1, 0, i + 1), at(1, 0, i));
        quad(at(0, n, i + 1), at(0, n, i), at(1, n, i), at(1, n, i + 1));
    }
    m.ComputeVertexNormals();
    return m;
}

// A UV sphere mesh (triangles at the poles), its seam's vertices doubled.
ON_Mesh sphereMesh(double r, int around, int rings)
{
    ON_Mesh m;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i <= around; ++i) {
            const double v = ON_PI * j / rings - ON_PI / 2, u = 2 * ON_PI * (i % around) / around;
            ON_3dPoint p(r * std::cos(v) * std::cos(u), r * std::cos(v) * std::sin(u), r * std::sin(v));
            for (int a = 0; a < 3; ++a)
                if (std::abs(p[a]) < 1e-9) p[a] = 0;
            m.SetVertex(m.VertexCount(), p);
        }
    auto at = [&](int i, int j) { return i + j * (around + 1); };
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < around; ++i) {
            ON_MeshFace f;
            f.vi[0] = at(i, j), f.vi[1] = at(i + 1, j), f.vi[2] = at(i + 1, j + 1), f.vi[3] = at(i, j + 1);
            if (j == 0) f.vi[1] = f.vi[2], f.vi[2] = f.vi[3];
            else if (j == rings - 1) f.vi[3] = f.vi[2];
            m.m_F.Append(f);
        }
    m.ComputeVertexNormals();
    return m;
}

ON_SubD subdSphere(double r, int faces)
{
    dn::PrimitiveShape sh;
    sh.kind = dn::PrimitiveShape::Kind::Sphere;
    sh.circle = ON_Circle(ON_xy_plane, r);
    dn::SubDFaceCounts c;
    c.quadSphere = true;
    c.sphereFaces = faces;
    auto s = dn::subdForShape(sh, c);
    return s ? *s : ON_SubD();
}

// A flat surface over [0, size]^2 with n x n control points.
ON_Brep flatSurface(double size, int n)
{
    ON_NurbsSurface ns(3, true, 4, 4, n, n);
    for (int d = 0; d < 2; ++d) ns.MakeClampedUniformKnotVector(d, size / (n - 3));
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) ns.SetCV(i, j, P(size * ns.GrevilleAbcissa(0, i) / ns.Domain(0).Max(), size * ns.GrevilleAbcissa(1, j) / ns.Domain(1).Max(), 0));
    ON_Brep b;
    ON_NurbsSurface* srf = new ON_NurbsSurface(ns);
    b.Create(srf);
    return b;
}

std::vector<ON_3dPoint> verticesOf(const ON_Geometry* g)
{
    std::vector<ON_3dPoint> out;
    if (const auto* m = ON_Mesh::Cast(g))
        for (int i = 0; i < m->VertexCount(); ++i) out.push_back(m->Vertex(i));
    return out;
}
double furthest(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b)
{
    if (a.size() != b.size()) return 1e300;
    double d = 0;
    for (size_t i = 0; i < a.size(); ++i) d = std::max(d, a[i].DistanceTo(b[i]));
    return d;
}

dn::SculptStrokeRequest request(dn::SculptBrush brush, double radius, std::vector<ON_3dPoint> points)
{
    dn::SculptStrokeRequest rq;
    rq.brush = brush;
    rq.radius = radius;
    rq.points = std::move(points);
    return rq;
}

bool hasNote(const dn::SculptStrokeReport& r, const char* words)
{
    for (const auto& n : r.notes)
        if (n.find(words) != std::string::npos) return true;
    return false;
}

const dn::SculptBrush kDepthBrushes[4] = {dn::SculptBrush::Clay, dn::SculptBrush::Standard, dn::SculptBrush::Inflate, dn::SculptBrush::Crease};

}  // namespace

// 2.4, row 1: on a flat mesh Depth=0.5 raises the stroke's middle by 0.5 within 5 % and adds volume; Depth=-0.5 the
// other way. All four brushes that take Depth.
TEST(sculpt_stroke_1_depth_on_a_flat_mesh)
{
    const ON_Mesh m = slab(10, 40, 6);
    for (dn::SculptBrush b : kDepthBrushes)
        for (double depth : {0.5, -0.5}) {
            auto rq = request(b, 3, {P(-5, 0, 0), P(5, 0, 0)});
            rq.depth = depth;
            const auto r = dn::sculptStroke(m, rq);
            CHECK(r.ok);
            if (!r.ok) continue;
            const auto& rep = r.report;
            std::printf("  mesh    %-8s Depth=%+.1f: middle %+.4f, strength %.2f, %d tries, volume %+.3f\n", dn::sculptBrushName(b), depth, rep.normal.middle,
                        rep.strength, rep.tries, rep.volume.after - rep.volume.before);
            CHECK(std::abs(rep.normal.middle - depth) <= 0.05 * 0.5);
            CHECK(rep.tries >= 1 && rep.tries <= 4);
            CHECK(rep.normal.asked && *rep.normal.asked == depth);
            CHECK(rep.volume.measured);
            CHECK(std::abs(rep.volume.before - 20 * 20 * 6) < 1e-6);
            CHECK(depth > 0 ? rep.volume.after > rep.volume.before : rep.volume.after < rep.volume.before);
            CHECK(!hasNote(rep, "Depth:"));
            // The mesh itself, measured here: the top's vertices on the stroke's line stand about that far out.
            const auto* out = ON_Mesh::Cast(r.geometry.get());
            CHECK(out && out->VertexCount() == m.VertexCount());
            if (!out) continue;
            std::vector<double> z;
            for (int i = 0; i < m.VertexCount(); ++i)
                if (const ON_3dPoint v = m.Vertex(i); v.z == 0 && std::abs(v.y) < 1e-9 && std::abs(v.x) <= 4) z.push_back(out->Vertex(i).z);
            std::sort(z.begin(), z.end());
            CHECK(!z.empty() && std::abs(z[z.size() / 2] - depth) <= 0.05 * 0.5);
            // The box grew (or not) upward only.
            if (b != dn::SculptBrush::Crease || depth > 0) CHECK(depth > 0 ? rep.boxMax.z > 0.4 : rep.boxMax.z < 1e-9);
            CHECK(std::abs(rep.boxMin.z) < 1e-9);
            CHECK(rep.hasWhere && std::abs(rep.whereCentre.y) < 0.2);
        }
    // Strength instead of Depth: nothing is tried, and the report still says how far it went.
    auto rq = request(dn::SculptBrush::Clay, 3, {P(-5, 0, 0), P(5, 0, 0)});
    rq.strength = 50;
    const auto r = dn::sculptStroke(m, rq);
    CHECK(r.ok && r.report.tries == 0 && !r.report.strengthFound && r.report.normal.middle > 0.1 && !r.report.normal.asked);
}

// 2.4, row 2: on a sphere, On=Surface between two points 90 degrees apart puts every dab on the surface (within 1e-6 of
// the radius); On=Space goes straight through, the middle dabs reach nothing, and the report says so.
TEST(sculpt_stroke_2_along_the_surface_or_straight)
{
    const double R = 10;
    const ON_Mesh m = sphereMesh(R, 64, 32);
    // The Mask brush moves nothing, so the dabs can be measured against the mesh as it is.
    auto rq = request(dn::SculptBrush::Mask, 1, {P(R, 0, 0), P(0, R, 0)});
    rq.strength = 100;
    auto r = dn::sculptStroke(m, rq);
    CHECK(r.ok && r.report.dabs > 50 && r.report.dabsEmpty == 0);
    double worst = 0, low = 1e300;
    for (const auto& p : r.report.path) {
        ON_3dPoint q;
        CHECK(dn::closestPointOn(m, p, q));
        worst = std::max(worst, p.DistanceTo(q));
        low = std::min(low, ON_3dVector(p).Length());
        CHECK(std::abs(p.z) < 0.05 * R);  // along the great circle through both (on a facet beside it)
    }
    std::printf("  On=Surface: %d dabs, furthest from the surface %.3g (limit %.3g), nearest to the centre %.4f\n", r.report.dabs, worst, 1e-6 * R, low);
    CHECK(worst < 1e-6 * R);
    CHECK(low > R * std::cos(ON_PI / 32) - 1e-9);  // never below the facets
    CHECK(r.report.maskChanged > 0 && r.report.pointsMoved == 0);
    CHECK(r.geometry && dn::hasSculptMask(*r.geometry));

    rq.onSurface = false;
    r = dn::sculptStroke(m, rq);
    CHECK(r.ok && r.report.dabsEmpty > 0 && r.report.dabsEmpty < r.report.dabs);
    CHECK(hasNote(r.report, "dabs had nothing within the radius"));
    CHECK(hasNote(r.report, "between points 1 and 2"));
    for (size_t k = 0; k < r.report.path.size(); ++k) {  // exactly on the straight line
        const ON_Line line(P(R, 0, 0), P(0, R, 0));
        CHECK(line.DistanceTo(r.report.path[k]) < 1e-9);
    }
    // A sculpting brush the same two ways: along the surface it raises the whole way; straight, only near the ends.
    auto clay = request(dn::SculptBrush::Clay, 1, {P(R, 0, 0), P(0, R, 0)});
    clay.strength = 100;
    const auto on = dn::sculptStroke(m, clay);
    clay.onSurface = false;
    const auto off = dn::sculptStroke(m, clay);
    CHECK(on.ok && off.ok && on.report.pointsMoved > 2 * off.report.pointsMoved);
    CHECK(on.report.volume.measured && on.report.volume.after > on.report.volume.before);
}

// 2.4, row 3: Move By=0,0,2 moves the place taken hold of by exactly (0, 0, 2).
TEST(sculpt_stroke_3_move_by_is_exact)
{
    const ON_Mesh m = slab(10, 40, 6);
    for (const ON_3dPoint at : {P(0, 0, 0), P(0.2, 0.15, 0), P(3.3, -1.21, 0.4)}) {
        auto rq = request(dn::SculptBrush::Move, 3, {at});
        rq.by = ON_3dVector(0, 0, 2);
        const auto r = dn::sculptStroke(m, rq);
        CHECK(r.ok && r.report.byMoved);
        if (!r.ok || !r.report.byMoved) continue;
        std::printf("  Move By=0,0,2 at (%g, %g): the place went (%.9f, %.9f, %.9f)\n", at.x, at.y, r.report.byMoved->x, r.report.byMoved->y, r.report.byMoved->z);
        CHECK((*r.report.byMoved - ON_3dVector(0, 0, 2)).Length() < 1e-9);
        CHECK(!hasNote(r.report, "By:"));
        // Measured on the mesh: the place on it under the point is 2 higher.
        ON_3dPoint q;
        CHECK(dn::closestPointOn(*r.geometry, P(at.x, at.y, 2), q));
        CHECK(std::abs(q.z - 2) < 1e-6 && std::abs(q.x - at.x) < 1e-6);
    }
    // At a vertex, that vertex itself.
    auto rq = request(dn::SculptBrush::Move, 3, {P(0, 0, 0)});
    rq.by = ON_3dVector(1, 0, 2);
    const auto r = dn::sculptStroke(m, rq);
    const auto* out = ON_Mesh::Cast(r.geometry.get());
    CHECK(r.ok && out);
    if (!out) return;
    bool found = false;
    for (int i = 0; i < m.VertexCount(); ++i)
        if (m.Vertex(i).DistanceTo(P(0, 0, 0)) < 1e-12) {
            found = true;
            CHECK(out->Vertex(i).DistanceTo(P(1, 0, 2)) < 1e-9);
        }
    CHECK(found);
    // Two points and no By: from the first to the second.
    auto two = request(dn::SculptBrush::Move, 3, {P(0, 0, 0), P(0, 0, 1.5)});
    const auto r2 = dn::sculptStroke(m, two);
    CHECK(r2.ok && r2.report.byMoved && (*r2.report.byMoved - ON_3dVector(0, 0, 1.5)).Length() < 1e-9);
}

// 2.4, row 4: one command, one undo step.
TEST(sculpt_stroke_4_one_undo_step)
{
    Session s;
    const auto id = s.doc.add(slab(10, 40, 6));
    const auto before = verticesOf(s.geometry(id));
    s.doc.setSelection({id});
    const size_t steps = s.doc.undoCount();
    s.type({"SculptStroke Brush=Clay Radius=3 Depth=0.5 Symmetry=X Points=2,0,0;6,0,0;6,4,0"});
    CHECK(!s.run.active());
    CHECK(s.said.find("SculptStroke: Clay, radius 3") != std::string::npos);
    CHECK(s.said.find("(x2 symmetry)") != std::string::npos);
    CHECK(s.said.find("along the normal: +0.5") != std::string::npos);
    CHECK(s.said.find("(asked +0.50)") != std::string::npos);
    CHECK(s.doc.undoCount() == steps + 1);
    CHECK(s.doc.undoName() == "SculptStroke");
    const auto after = verticesOf(s.geometry(id));
    CHECK(furthest(before, after) > 0.4);
    // Mirrored across x = 0 exactly.
    for (size_t i = 0; i < after.size(); ++i)
        if (after[i].z > 0.3 && after[i].x > 0.1) {
            bool twin = false;
            for (size_t j = 0; j < after.size() && !twin; ++j) twin = after[j].DistanceTo(P(-after[i].x, after[i].y, after[i].z)) < 1e-9;
            CHECK(twin);
            if (!twin) break;
        }
    CHECK((s.doc.selected() == std::vector<dn::ObjectId>{id}));  // still selected, the same object
    CHECK(s.doc.undo());
    CHECK(furthest(before, verticesOf(s.geometry(id))) == 0);
    CHECK(s.doc.undoCount() == steps);
    CHECK(s.doc.redo());
    CHECK(furthest(after, verticesOf(s.geometry(id))) == 0);
    // Two objects: still one step, a report for each.
    Session t;
    const auto a = t.doc.add(slab(10, 20, 6)), b = t.doc.add(slab(10, 20, 6));
    const size_t steps2 = t.doc.undoCount();
    t.type({("SculptStroke Id=" + std::to_string(a) + "," + std::to_string(b) + " Brush=Standard Radius=3 Strength=80 Points=0,0,0").c_str()});
    CHECK(t.doc.undoCount() == steps2 + 1);
    CHECK(dn::lastSculptStroke().reports.size() == 2);
    CHECK(t.said.find("object " + std::to_string(b) + ":") != std::string::npos);
    CHECK(t.doc.undo());
    CHECK(furthest(verticesOf(t.geometry(a)), verticesOf(t.geometry(b))) == 0 && t.doc.undoCount() == steps2);
}

// 2.4, row 5: a mesh (above), a SubD and a surface: each stays what it is and reaches the depth.
TEST(sculpt_stroke_5_subd_and_surface)
{
    const ON_SubD sub = subdSphere(10, 8);
    CHECK(sub.FaceCount() > 0);
    const ON_Brep srf = flatSurface(20, 24);
    CHECK(srf.IsValid());
    for (dn::SculptBrush b : kDepthBrushes) {
        auto rq = request(b, 4, {P(0, -3, 10), P(0, 3, 10)});
        rq.depth = 0.5;
        const auto r = dn::sculptStroke(sub, rq);
        CHECK(r.ok && ON_SubD::Cast(r.geometry.get()));
        if (r.ok)
            std::printf("  SubD    %-8s Depth=+0.5: middle %+.4f, strength %.2f, %d tries, volume %+.3f%s\n", dn::sculptBrushName(b), r.report.normal.middle,
                        r.report.strength, r.report.tries, r.report.volume.after - r.report.volume.before, hasNote(r.report, "Depth:") ? "  (not reached)" : "");
        if (b == dn::SculptBrush::Clay || b == dn::SculptBrush::Standard) {
            CHECK(r.ok && std::abs(r.report.normal.middle - 0.5) <= 0.025);
            CHECK(r.ok && r.report.volume.measured && r.report.volume.approximate && r.report.volume.after > r.report.volume.before);
            // The SubD itself: its surface above the stroke's middle stands about 0.5 further out.
            if (const auto* out = ON_SubD::Cast(r.geometry.get())) {
                double top = 0;
                for (const ON_SubDVertex* v = out->FirstVertex(); v; v = v->m_next_vertex) top = std::max(top, v->SurfacePoint().z);
                double top0 = 0;
                for (const ON_SubDVertex* v = sub.FirstVertex(); v; v = v->m_next_vertex) top0 = std::max(top0, v->SurfacePoint().z);
                std::printf("          the SubD itself: its highest limit point %.4f above where it was\n", top - top0);
                CHECK(top - top0 > 0.35 && top - top0 < 0.7);
            }
        }
        auto rs = request(b, 3, {P(4, 10, 0), P(16, 10, 0)});
        rs.depth = 0.5;
        const auto q = dn::sculptStroke(srf, rs);
        CHECK(q.ok && ON_Brep::Cast(q.geometry.get()));
        if (q.ok)
            std::printf("  surface %-8s Depth=+0.5: middle %+.4f, strength %.2f, %d tries%s\n", dn::sculptBrushName(b), q.report.normal.middle, q.report.strength,
                        q.report.tries, hasNote(q.report, "Depth:") ? "  (not reached)" : "");
        if (b == dn::SculptBrush::Clay || b == dn::SculptBrush::Standard) {
            CHECK(q.ok && std::abs(q.report.normal.middle - 0.5) <= 0.025);
            CHECK(q.ok && !q.report.volume.measured && q.report.volume.why == "the object is not closed");
            if (const auto* out = ON_Brep::Cast(q.geometry.get())) {
                CHECK(out->IsValid() && out->m_F.Count() == 1);
                // The surface itself at the stroke's middle.
                ON_3dPoint on;
                CHECK(dn::closestPointOn(*out, P(10, 10, 0.5), on));
                std::printf("          the surface itself at the stroke's middle: z %.4f\n", on.z);
                CHECK(std::abs(on.z - 0.5) <= 0.025);
            }
        }
    }
    // Through the command, on the SubD.
    Session s;
    const auto id = s.doc.add(sub);
    s.doc.setSelection({id});
    s.type({"SculptStroke Brush=Clay Radius=4 Depth=0.5 Points=0,-3,10;0,3,10"});
    CHECK(ON_SubD::Cast(s.geometry(id)));
    CHECK(s.doc.undoName() == "SculptStroke");
    CHECK(s.said.find("of the net of its limit points") != std::string::npos);
}

// 2.4, row 6: Dry=Yes changes nothing and reports what the stroke would do, the same as doing it.
TEST(sculpt_stroke_6_dry_run)
{
    Session s;
    const auto id = s.doc.add(slab(10, 40, 6));
    s.doc.setSelection({id});
    const auto before = s.doc.find(id)->geometry;
    const size_t steps = s.doc.undoCount();
    const auto revision = s.doc.revision();
    const auto serial = dn::lastSculptStroke().serial;
    s.type({"SculptStroke Brush=Inflate Radius=2.5 Depth=-0.4 Points=-3,1,0;3,2,0 Dry=Yes"});
    CHECK(!s.run.active());
    CHECK(s.doc.find(id)->geometry == before);  // the very same geometry
    CHECK(s.doc.undoCount() == steps);
    CHECK(s.doc.revision() == revision);
    CHECK(dn::lastSculptStroke().serial == serial + 1 && dn::lastSculptStroke().dry);
    CHECK(s.said.find("dry run: nothing was changed") != std::string::npos);
    CHECK(dn::lastSculptStroke().reports.size() == 1);
    const std::string dry = dn::sculptStrokeText(dn::lastSculptStroke().reports[0].second);
    s.said.clear();
    s.type({"SculptStroke Brush=Inflate Radius=2.5 Depth=-0.4 Points=-3,1,0;3,2,0"});
    CHECK(s.doc.find(id)->geometry != before && s.doc.undoCount() == steps + 1);
    CHECK(!dn::lastSculptStroke().dry);
    const std::string real = dn::sculptStrokeText(dn::lastSculptStroke().reports[0].second);
    CHECK(dry == real);
    CHECK(real.find("along the normal: -0.4") != std::string::npos);
    CHECK(s.said.find(real) != std::string::npos);
}

// 2.4, row 7: the notes: a mesh too coarse for the radius, a stroke the mask holds back, nothing within the radius.
TEST(sculpt_stroke_7_notes)
{
    // Coarse: edges of 1, a radius of 0.6; the line it suggests runs and adds points there.
    {
        Session s;
        const auto id = s.doc.add(slab(10, 20, 6));
        s.doc.setSelection({id});
        s.type({"SculptStroke Brush=Clay Radius=0.6 Depth=0.2 Points=0.3,0.2,0"});
        const auto rep = dn::lastSculptStroke().reports.at(0).second;
        CHECK(hasNote(rep, "Coarse here"));
        CHECK(rep.suggest.rfind("SculptSubdividePatch Radius=", 0) == 0);
        CHECK(s.said.find(rep.suggest) != std::string::npos);
        const int points = ON_Mesh::Cast(s.geometry(id))->VertexCount();
        s.type({rep.suggest.c_str()});
        CHECK(!s.run.active());
        CHECK(ON_Mesh::Cast(s.geometry(id))->VertexCount() > points);
        // Now there are points under the brush: no such note, and the depth is reached.
        s.doc.setSelection({id});
        s.type({"SculptStroke Brush=Clay Radius=0.6 Depth=0.2 Points=0.3,0.2,0 Dry=Yes"});
        const auto fine = dn::lastSculptStroke().reports.at(0).second;
        std::printf("  after the suggested line: %s\n", dn::sculptStrokeText(fine).c_str());
        CHECK(!hasNote(fine, "Coarse here"));
        CHECK(std::abs(fine.normal.middle - 0.2) <= 0.01);
    }
    // Masked: the stroke's middle masked whole, so the depth cannot be reached, and the report says why.
    {
        ON_Mesh m = slab(10, 40, 6);
        auto mask = request(dn::SculptBrush::Mask, 2, {P(0, 0, 0)});
        mask.strength = 500;
        mask.falloff = dn::SculptFalloff::Flat;
        const auto masked = dn::sculptStroke(m, mask);
        CHECK(masked.ok && masked.report.maskChanged > 0 && masked.report.pointsMoved == 0);
        auto rq = request(dn::SculptBrush::Clay, 3, {P(-1, 0, 0), P(1, 0, 0)});
        rq.depth = 0.5;
        const auto r = dn::sculptStroke(*masked.geometry, rq);
        CHECK(r.ok);
        CHECK(hasNote(r.report, "Masked:"));
        CHECK(hasNote(r.report, "Depth: asked +0.50, reached"));
        CHECK(hasNote(r.report, "because the stroke's middle is masked"));
        CHECK(std::abs(r.report.normal.middle) < 0.25);
        // Half over the mask: said, the depth still reached on the free half.
        auto half = request(dn::SculptBrush::Clay, 3, {P(1.5, 0, 0), P(9, 0, 0)});
        half.depth = 0.5;
        const auto h = dn::sculptStroke(*masked.geometry, half);
        CHECK(h.ok && hasNote(h.report, "Masked:") && std::abs(h.report.normal.middle - 0.5) <= 0.025);
    }
    // Nothing within the radius: the point named, how far the surface is, nothing changed, no undo step.
    {
        Session s;
        const auto id = s.doc.add(slab(10, 40, 6));
        s.doc.setSelection({id});
        const auto before = s.doc.find(id)->geometry;
        const size_t steps = s.doc.undoCount();
        s.type({"SculptStroke Brush=Clay Radius=1 Strength=50 On=Space Points=0,0,0;0,0,8.2 Dry=Yes"});
        const auto rep = dn::lastSculptStroke().reports.at(0).second;
        CHECK(hasNote(rep, "Nothing within the radius at point 2: the nearest surface is 8.20 away"));
        CHECK(!hasNote(rep, "at point 1"));
        s.said.clear();
        s.type({"SculptStroke Brush=Clay Radius=1 Depth=0.3 On=Space Points=0,0,7.2"});
        const auto none = dn::lastSculptStroke().reports.at(0).second;
        CHECK(!none.changed && none.pointsMoved == 0);
        CHECK(hasNote(none, "Nothing within the radius at point 1: the nearest surface is 7.20 away"));
        CHECK(hasNote(none, "because nothing was within the radius"));
        CHECK(s.said.find("0 points moved") != std::string::npos);
        // On=Surface brings a far point onto the object, and says so.
        s.type({"SculptStroke Brush=Clay Radius=1 Depth=0.3 Points=0,0,7.2 Dry=Yes"});
        const auto brought = dn::lastSculptStroke().reports.at(0).second;
        CHECK(brought.pointsMoved > 0 && hasNote(brought, "Point 1 was 7.20 from the surface"));
        (void)before;
        (void)steps;
    }
    // An open mesh: no volume, and why.
    {
        ON_Mesh open = sphereMesh(10, 32, 16);
        open.m_F.Remove(40);
        auto rq = request(dn::SculptBrush::Standard, 3, {P(0, 0, 10)});
        rq.strength = 100;
        const auto r = dn::sculptStroke(open, rq);
        CHECK(r.ok && !r.report.volume.measured && r.report.volume.why == "the object is not closed");
        CHECK(dn::sculptStrokeText(r.report).find("volume not given: the object is not closed") != std::string::npos);
    }
}

// 2.4, row 8: the options start from their defaults at each run, and Sculpt's remembered settings stay as they were.
TEST(sculpt_stroke_8_options_not_remembered)
{
    Session s;
    dn::SculptSettings& kept = dn::rememberedSculpt();
    kept.brush = dn::SculptBrush::Pinch;
    kept.radius = 1.75;
    kept.strength = 77;
    kept.symX = false, kept.symY = true;
    kept.falloff = dn::SculptFalloff::Sharp;
    kept.spacing = 0.4;
    kept.invert = true;
    const auto id = s.doc.add(slab(10, 40, 6));
    s.doc.setSelection({id});
    s.type({"SculptStroke Brush=Inflate Radius=3 Strength=120 Symmetry=X Falloff=Linear Spacing=0.3 Invert=Yes Points=3,0,0;5,0,0"});
    auto rep = dn::lastSculptStroke().reports.at(0).second;
    CHECK(rep.brush == dn::SculptBrush::Inflate && rep.radius == 3 && rep.copies == 2 && rep.strength == 120);
    CHECK(rep.normal.middle < 0);  // inverted
    // The next run, with nothing but its points: Clay, strength 50, no symmetry, not inverted; the radius is Sculpt's.
    s.type({"SculptStroke Points=3,3,0;5,3,0"});
    rep = dn::lastSculptStroke().reports.at(0).second;
    CHECK(rep.brush == dn::SculptBrush::Clay && rep.copies == 1 && rep.strength == 50 && rep.radius == 1.75);
    CHECK(rep.normal.middle > 0);
    CHECK(rep.dabs == 1 + int(std::ceil(2 / (0.15 * 1.75) - 1e-9)));  // Spacing back at 0.15
    CHECK(kept.brush == dn::SculptBrush::Pinch && kept.radius == 1.75 && kept.strength == 77 && !kept.symX && kept.symY && !kept.symZ);
    CHECK(kept.falloff == dn::SculptFalloff::Sharp && kept.spacing == 0.4 && kept.invert);
    // Sculpt has no radius yet: a tenth of the object's size, and still none remembered.
    kept.radius = 0;
    s.type({"SculptStroke Points=-3,3,0 Dry=Yes"});
    rep = dn::lastSculptStroke().reports.at(0).second;
    CHECK(std::abs(rep.radius - 0.1 * s.geometry(id)->BoundingBox().Diagonal().Length()) < 1e-9);
    CHECK(kept.radius == 0);
    dn::rememberedSculpt() = dn::SculptSettings{};
}

// The other brushes, and what is refused.
TEST(sculpt_stroke_9_other_brushes_and_refusals)
{
    const ON_Mesh ball = sphereMesh(10, 64, 32);
    // SnakeHook pulls the place it takes hold of By (within 5 %), adding faces as it goes.
    {
        auto rq = request(dn::SculptBrush::SnakeHook, 2.5, {P(0, 0, 10)});
        rq.by = ON_3dVector(0, 0, 4);
        const auto r = dn::sculptStroke(ball, rq);
        CHECK(r.ok && r.report.byMoved);
        if (r.ok && r.report.byMoved) {
            std::printf("  SnakeHook By=0,0,4: the place went (%.3f, %.3f, %.3f), strength %.1f, %d tries, %+d points\n", r.report.byMoved->x, r.report.byMoved->y,
                        r.report.byMoved->z, r.report.strength, r.report.tries, r.report.pointsAdded);
            CHECK(std::abs(r.report.byMoved->z - 4) <= 0.2);
            const auto* out = ON_Mesh::Cast(r.geometry.get());
            CHECK(out && out->IsValid() && out->BoundingBox().m_max.z > 13.5);
            CHECK(r.report.pointsAdded != 0 && hasNote(r.report, "Dynamic topology"));
            CHECK(r.report.volume.measured && r.report.volume.after > r.report.volume.before);
        }
        rq.dynTopo = false;
        const auto plain = dn::sculptStroke(ball, rq);
        CHECK(plain.ok && plain.report.pointsAdded == 0 && ON_Mesh::Cast(plain.geometry.get())->VertexCount() == ball.VertexCount());
    }
    // Twist turns the points round the normal: sideways, hardly along it.
    {
        auto rq = request(dn::SculptBrush::Twist, 3, {P(0, 0, 10), P(1.5, 0, 10)});
        rq.strength = 100;
        const auto r = dn::sculptStroke(ball, rq);
        CHECK(r.ok && r.report.pointsMoved > 0 && r.report.sideways > 5 * std::abs(r.report.normal.middle));
        auto one = request(dn::SculptBrush::Twist, 3, {P(0, 0, 10)});
        CHECK(!dn::sculptStroke(ball, one).ok);
    }
    // Smooth, Flatten, Pinch run with a strength.
    for (dn::SculptBrush b : {dn::SculptBrush::Smooth, dn::SculptBrush::Flatten, dn::SculptBrush::Pinch}) {
        auto rq = request(b, 3, {P(0, 0, 10), P(2, 0, 9.8)});
        rq.strength = 100;
        const auto r = dn::sculptStroke(ball, rq);
        CHECK(r.ok && r.report.pointsMoved > 0 && r.geometry);
    }
    // Refused, with nothing changed and no undo step.
    Session s;
    const auto id = s.doc.add(slab(10, 20, 6));
    s.doc.setSelection({id});
    const auto before = s.doc.find(id)->geometry;
    const size_t steps = s.doc.undoCount();
    const auto serial = dn::lastSculptStroke().serial;
    for (const char* line : {"SculptStroke Brush=Move Depth=0.5 Points=0,0,0", "SculptStroke Brush=Clay By=0,0,1 Points=0,0,0", "SculptStroke Brush=Clay Depth=0.5 Strength=50 Points=0,0,0",
                             "SculptStroke Brush=Clay Depth=0 Points=0,0,0", "SculptStroke Brush=Move Points=0,0,0", "SculptStroke Brush=Clay Radius=-1 Points=0,0,0",
                             "SculptStroke Brush=Clay Points=0,0", "SculptStroke Brush=Putty Points=0,0,0", "SculptStroke Bruhs=Clay Points=0,0,0",
                             "SculptStroke Brush=Clay Strength=900 Points=0,0,0", "SculptStroke Id=987 Points=0,0,0", "SculptStroke Brush=Smooth Depth=0.2 Points=0,0,0"}) {
        s.said.clear();
        s.type({line});
        CHECK(!s.run.active());
        CHECK(s.said.find("SculptStroke: ") != std::string::npos);
        CHECK(s.said.find("Nothing was changed") != std::string::npos);
        CHECK(s.doc.find(id)->geometry == before && s.doc.undoCount() == steps && dn::lastSculptStroke().serial == serial);
    }
    // Nothing that can be sculpted is selected.
    s.doc.clearSelection();
    s.said.clear();
    s.type({"SculptStroke Points=0,0,0"});
    CHECK(!s.run.active() && s.said.find("nothing to sculpt") != std::string::npos);
    // Started bare, it asks for its options; Enter with them runs it.
    s.doc.setSelection({id});
    s.type({"SculptStroke"});
    CHECK(s.run.active());
    s.type({"Brush=Standard", "Radius=2", "Strength=100", "Points=1,1,0"});
    CHECK(s.run.active());
    dn::Input enter;
    enter.kind = dn::Input::Kind::Enter;
    s.run.input(enter);
    CHECK(!s.run.active() && s.doc.undoCount() == steps + 1 && s.doc.undoName() == "SculptStroke");
}
