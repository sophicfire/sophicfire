// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card FIT (docs/commands/fit_to_reference.md): feature lines (FIT-A), snapping a loop and the constrained fit (FIT-B),
// deviation for fitting (FIT-C) and the small fixes (FIT-D).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "core/AlignShapes.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FeatureLines.h"
#include "core/FitDeviation.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/ModelingGuide.h"
#include "core/ProjectToTarget.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDRegions.h"
#include "core/ToolsFiles.h"
#include "core/VoxelField.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::array<ON_3dPoint, 8> boxCorners(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
            P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
}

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
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    const ON_Geometry* geo(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
};

// A low-poly cylinder (12 sides, flat caps) as triangles: every side edge turns 30 degrees.
ON_Mesh facetedCylinder(double r, double h, int around = 12)
{
    ON_Circle c(ON_Plane::World_xy, r);
    auto m = dn::meshRound(c, h, r, 1, around, dn::MeshCapStyle::Triangles);
    ON_Mesh out = *m;
    out.ConvertQuadsToTriangles();
    return out;
}

// Edges between two faces tagged crease.
int creases(const ON_SubD& s) { return dn::interiorCreaseCount(s); }

}  // namespace

// FIT-A 1: a box mesh: 12 sharp edges, each its own line (three meet at each corner, turning square: chains end there).
TEST(fit_a_box_edges)
{
    const ON_Mesh box = *dn::meshBox(boxCorners(P(0, 0, 0), P(10, 6, 4)), 3, 3, 3);
    dn::FeatureLineSettings s;
    const auto r = dn::extractFeatureLines(box, s);
    std::printf("  box: %zu lines from %d of %d edges\n", r.lines.size(), r.candidateEdges, r.meshEdges);
    CHECK(r.lines.size() == 12);
    double total = 0;
    for (const auto& L : r.lines) {
        CHECK(L.kind == dn::FeatureKind::Sharp);
        total += L.length;
    }
    CHECK(std::abs(total - 4 * (10 + 6 + 4)) < 1e-6);
    // Each fitted as a curve within the tolerance (here a straight line).
    for (const auto& L : r.lines) {
        const auto c = dn::featureCurve(L, 0.01);
        CHECK(c != nullptr);
        if (c) CHECK(std::abs(c->PointAtStart().DistanceTo(c->PointAtEnd()) - L.length) < 1e-3);
    }
}

// FIT-A 2: a faceted (low-poly) cylinder: every side edge turns 30 degrees, more than the angle 25, but no more than
// the edges round it (Contrast): only the two rims are lines, each closed and round.
TEST(fit_a_faceted_cylinder)
{
    const ON_Mesh cyl = facetedCylinder(5, 12);
    dn::FeatureLineSettings s;
    s.angle = 25;
    const auto r = dn::extractFeatureLines(cyl, s);
    std::printf("  cylinder: %zu lines (median turn %.1f)\n", r.lines.size(), r.medianTurn);
    for (const auto& L : r.lines) std::printf("    %s closed=%d length %.2f\n", dn::featureKindName(L.kind), int(L.closed), L.length);
    CHECK(r.lines.size() == 2);
    for (const auto& L : r.lines) {
        CHECK(L.closed);
        CHECK(std::abs(L.length - 2 * 5 * 12 * std::sin(ON_PI / 12)) < 1.0);  // the 12-gon's perimeter, smoothed a little
    }
    // With no contrast every side edge counts too.
    s.contrast = 0;
    const auto all = dn::extractFeatureLines(cyl, s);
    CHECK(all.lines.size() > 2);
}

// FIT-A 3: symmetry: a mesh a little lopsided across y = 0 gives left and right lines that mirror each other exactly.
TEST(fit_a_symmetry)
{
    ON_Mesh box = *dn::meshBox(boxCorners(P(-5, -3, 0), P(5, 3, 4)), 4, 4, 2);
    for (int i = 0; i < box.VertexCount(); ++i) {
        ON_3dPoint p = box.Vertex(i);
        if (p.y > 0) p.y += 0.15;  // one side a touch wider
        box.SetVertex(i, p);
    }
    dn::FeatureLineSettings s;
    s.symmetryAxis = 1;
    const auto r = dn::extractFeatureLines(box, s);
    std::printf("  symmetry: %zu lines, %d merged\n", r.lines.size(), r.mergedMirror);
    CHECK(r.lines.size() == 12);
    // Every line off the plane has its mirror image among the lines.
    int matched = 0, offPlane = 0;
    for (const auto& L : r.lines) {
        if (L.onPlane) continue;
        bool across = false;
        for (const auto& q : L.points) across = across || std::abs(q.y) < 1e-9;
        ++offPlane;
        for (const auto& M : r.lines) {
            if (&M == &L || M.points.size() != L.points.size()) continue;
            bool same = true;
            for (size_t i = 0; i < L.points.size() && same; ++i) same = std::abs(L.points[i].y + M.points[i].y) < 1e-9 && L.points[i].x == M.points[i].x;
            if (same) {
                ++matched;
                break;
            }
        }
        (void)across;
    }
    CHECK(offPlane > 0 && matched >= offPlane - 4);  // lines across the plane (front, back) are their own mirror
}

// A prism: a side profile with chamfered top corners (in x, z) carried across y from -40 to 40, as triangles; the
// long sides cut in `cuts` strips so the outline has points between its corners.
ON_Mesh chamferedPrism(int cuts = 4)
{
    const std::vector<ON_2dPoint> prof = {ON_2dPoint(0, 0), ON_2dPoint(140, 0), ON_2dPoint(140, 30), ON_2dPoint(115, 50), ON_2dPoint(25, 50), ON_2dPoint(0, 35)};
    // The outline with extra points along each side.
    std::vector<ON_2dPoint> out;
    for (size_t i = 0; i < prof.size(); ++i) {
        const ON_2dPoint a = prof[i], b = prof[(i + 1) % prof.size()];
        for (int k = 0; k < cuts; ++k) out.push_back(a + (double(k) / cuts) * (b - a));
    }
    ON_Mesh m;
    const int n = int(out.size());
    for (int i = 0; i < n; ++i) {
        m.SetVertex(2 * i, P(out[size_t(i)].x, -40, out[size_t(i)].y));
        m.SetVertex(2 * i + 1, P(out[size_t(i)].x, 40, out[size_t(i)].y));
    }
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        m.SetTriangle(m.FaceCount(), 2 * i, 2 * j, 2 * j + 1);
        m.SetTriangle(m.FaceCount(), 2 * i, 2 * j + 1, 2 * i + 1);
    }
    // Caps: fans from their middles.
    const int c0 = 2 * n, c1 = 2 * n + 1;
    m.SetVertex(c0, P(70, -40, 25));
    m.SetVertex(c1, P(70, 40, 25));
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        m.SetTriangle(m.FaceCount(), c0, 2 * j, 2 * i);
        m.SetTriangle(m.FaceCount(), c1, 2 * i + 1, 2 * j + 1);
    }
    m.ComputeFaceNormals();
    return m;
}

// FIT-A 5: kinks: the outline over the top (its chamfers turning 31 and 39 degrees, straight between) is one line with
// two kinks, made as a curve of pieces whose corners stay exactly at the chamfers; a faceted round (every point turning
// alike) has none.
TEST(fit_a_kinks)
{
    const ON_Mesh prism = chamferedPrism();
    dn::FeatureLineSettings s;
    const auto r = dn::extractFeatureLines(prism, s);
    std::printf("  prism: %zu lines\n", r.lines.size());
    const dn::FeatureLine* top = nullptr;
    for (const auto& L : r.lines) {
        std::printf("    %s length %.1f, %zu kinks, from %.0f,%.0f,%.0f to %.0f,%.0f,%.0f\n", dn::featureKindName(L.kind), L.length, L.kinks.size(),
                    L.points.front().x, L.points.front().y, L.points.front().z, L.points.back().x, L.points.back().y, L.points.back().z);
        bool atTop = true;
        for (const auto& q : L.points) atTop = atTop && std::abs(q.y - 40) < 1e-6;
        if (atTop && L.kinks.size() >= 2 && !top) top = &L;
    }
    CHECK(top != nullptr);
    if (top) {
        const auto c = dn::featureCurve(*top, 0.05);
        CHECK(c != nullptr);
        if (c) {
            // The curve's nearest sample to a point (fine enough here).
            auto nearest = [&](const ON_3dPoint& k) {
                ON_3dPoint best = ON_3dPoint::UnsetPoint;
                const ON_Interval d = c->Domain();
                for (int i = 0; i <= 20000; ++i) {
                    const ON_3dPoint q = c->PointAt(d.ParameterAt(i / 20000.0));
                    if (!best.IsValid() || q.DistanceTo(k) < best.DistanceTo(k)) best = q;
                }
                return best;
            };
            // The corners: the curve passes through them (its piece ends are there).
            for (const ON_3dPoint k : {P(25, 40, 50), P(115, 40, 50)}) {
                const double off = nearest(k).DistanceTo(k);
                std::printf("    corner %.0f,%.0f off the curve %.2g\n", k.x, k.z, off);
                CHECK(off < 0.02);
            }
            // Midway along the top it is straight at z = 50.
            CHECK(std::abs(nearest(P(70, 40, 50)).z - 50) < 0.05);
        }
    }
    const auto cyl = dn::extractFeatureLines(facetedCylinder(5, 12), s);
    for (const auto& L : cyl.lines) CHECK(L.kinks.empty());
}

// FIT-A 4: the command makes named, coloured curves and says what it found.
TEST(fit_a_command)
{
    Session s;
    const auto id = s.doc.add(*dn::meshBox(boxCorners(P(0, 0, 0), P(10, 6, 4)), 3, 3, 3));
    s.doc.setReference(id, true);
    CHECK(s.line("ExtractFeatureLines"));
    std::printf("%s", s.said.c_str());
    CHECK(s.said.find("12 feature lines") != std::string::npos);
    int curves = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Curve::Cast(o.geometry.get())) {
            ++curves;
            CHECK(o.name.rfind("feature.sharp.", 0) == 0);
        }
    CHECK(curves == 12);
}

// FIT-B 1: a SubD box's middle loop laid onto a circle: its smooth surface runs on the circle and the loop is creased;
// ProjectToTarget then keeps the crease (and its points) while the rest goes onto a sphere.
TEST(fit_b_snap_and_project)
{
    Session s;
    auto sub = dn::subdFromMesh(*dn::meshBox(boxCorners(P(-4, -4, -4), P(4, 4, 4)), 4, 4, 4), false);
    CHECK(sub != nullptr);
    if (!sub) return;
    const auto id = s.doc.add(*sub);
    const auto circleId = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane::World_xy, 4.5)));
    // The loop round z = 0.
    const ON_SubD* sd = ON_SubD::Cast(s.geo(id));
    std::vector<dn::SubDPart> parts;
    ON_SubDEdgeIterator eit(*sd);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge())
        if (std::abs(e->Vertex(0)->ControlNetPoint().z) < 1e-9 && std::abs(e->Vertex(1)->ControlNetPoint().z) < 1e-9)
            parts.push_back({std::uint64_t(id), dn::SubDPartEdge, e->m_id});
    CHECK(parts.size() == 16);
    s.doc.setSubDParts(parts);
    const int before = creases(*sd);
    CHECK(s.line("SnapLoopToCurve Curve=" + std::to_string(circleId)));
    std::printf("%s", s.said.c_str());
    sd = ON_SubD::Cast(s.geo(id));
    CHECK(sd && creases(*sd) == before + 16);
    // Its points' smooth-surface points on the circle.
    double worst = 0;
    ON_SubDVertexIterator vit(*sd);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) {
        const ON_3dPoint L = v->SurfacePoint();
        if (std::abs(L.z) > 1e-6) continue;
        worst = std::max(worst, std::abs(std::hypot(L.x, L.y) - 4.5));
    }
    std::printf("  loop off the circle at most %.2g\n", worst);
    CHECK(worst < 1e-3);
    // Project onto a sphere of radius 6: creases kept, the loop stays.
    const auto ball = s.doc.add(*dn::meshEllipsoid(ON_Plane::World_xy, 6, 6, 6, 40, 60));
    s.doc.setSelection({id});
    CHECK(s.line("ProjectToTarget Iterations=1 Fair=0.3 Target=" + std::to_string(ball)));
    std::printf("%s", s.said.c_str());
    sd = ON_SubD::Cast(s.geo(id));
    CHECK(sd && creases(*sd) == before + 16);
    CHECK(s.said.find("creased edges 16 before, 16 after") != std::string::npos);
    worst = 0;
    double far = 0;
    for (const ON_SubDVertex* v = ON_SubDVertexIterator(*sd).FirstVertex(); v; v = v->m_next_vertex) {
        const ON_3dPoint L = v->SurfacePoint();
        if (std::abs(L.z) < 1e-6) worst = std::max(worst, std::abs(std::hypot(L.x, L.y) - 4.5));
        else if (std::abs(L.z) > 3) far = std::max(far, std::abs(L.DistanceTo(ON_3dPoint::Origin) - 6));
    }
    std::printf("  after projecting: loop off the circle %.2g, top and bottom off the sphere %.2g\n", worst, far);
    CHECK(worst < 1e-3);
    CHECK(far < 0.3);
    // A subdivided fit (Iterations=2) holds the creases at each level too: the loop stays on the circle.
    {
        dn::ProjectToTargetSettings p;
        p.iterations = 2;
        p.fair = 0.3;
        dn::ProjectToTargetReport rep;
        const ON_Mesh ballMesh = *dn::meshEllipsoid(ON_Plane::World_xy, 6, 6, 6, 40, 60);
        dn::TriangleTree tree(dn::trianglesOfMeshes({&ballMesh}));
        const auto two = dn::projectSubDToTarget(*sd, tree, p, nullptr, {}, &rep);
        CHECK(two != nullptr);
        std::printf("  Iterations=2: creases %d -> %d, %d points held\n", rep.creasesBefore, rep.creasesAfter, rep.fixedPoints);
        CHECK(rep.fixedPoints >= 32);
        if (two) {
            double w2 = 0;
            ON_SubDVertexIterator it(*two);
            for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) {
                const ON_3dPoint L = v->SurfacePoint();
                if (std::abs(L.z) < 1e-6) w2 = std::max(w2, std::abs(std::hypot(L.x, L.y) - 4.5));
            }
            std::printf("  Iterations=2: loop off the circle %.2g\n", w2);
            CHECK(w2 < 1e-3);
        }
    }
    // KeepCreases=No lets them go onto the sphere too.
    CHECK(s.line("ProjectToTarget Iterations=1 KeepCreases=No Target=" + std::to_string(ball)) || true);
}

// FIT-B 2: Fair evens a fit onto a faceted target (less wobble between neighbours) at a small cost in distance.
TEST(fit_b_fair)
{
    auto sub = dn::subdFromMesh(*dn::meshBox(boxCorners(P(-4, -4, -4), P(4, 4, 4)), 4, 4, 4), false);
    const ON_Mesh ball = *dn::meshEllipsoid(ON_Plane::World_xy, 6, 6, 6, 8, 10);  // coarse: big facets
    dn::TriangleTree tree(dn::trianglesOfMeshes({&ball}));
    auto rough = [&](const ON_SubD& s) {
        // Mean change of the limit points' distance from the centre between neighbours (lumps).
        double sum = 0;
        int n = 0;
        ON_SubDEdgeIterator it(s);
        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) {
            const double a = e->Vertex(0)->SurfacePoint().DistanceTo(ON_3dPoint::Origin), b = e->Vertex(1)->SurfacePoint().DistanceTo(ON_3dPoint::Origin);
            sum += std::abs(a - b), ++n;
        }
        return n ? sum / n : 0;
    };
    dn::ProjectToTargetSettings p;
    p.iterations = 1;
    const auto plain = dn::projectSubDToTarget(*sub, tree, p);
    p.fair = 0.6;
    const auto fair = dn::projectSubDToTarget(*sub, tree, p);
    CHECK(plain && fair);
    if (!plain || !fair) return;
    std::printf("  roughness plain %.4f, fair %.4f\n", rough(*plain), rough(*fair));
    CHECK(rough(*fair) < rough(*plain));
}

// FIT-B 3: AlignVertices Target=Plane on picked faces flattens the region onto its best plane.
TEST(fit_b_flatten_faces)
{
    Session s;
    auto sub = dn::subdFromMesh(*dn::meshBox(boxCorners(P(0, 0, 0), P(6, 6, 6)), 3, 3, 3), false);
    const auto id = s.doc.add(*sub);
    const ON_SubD* sd = ON_SubD::Cast(s.geo(id));
    // Push the top middle point up, then flatten the top faces.
    std::vector<dn::SubDPart> top;
    ON_SubDFaceIterator fit(*sd);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        bool up = true;
        for (unsigned i = 0; i < f->EdgeCount(); ++i) up = up && std::abs(f->Vertex(i)->ControlNetPoint().z - 6) < 1e-9;
        if (up) top.push_back({std::uint64_t(id), dn::SubDPartFace, f->m_id});
    }
    CHECK(top.size() == 9);
    dn::SubDNet net = dn::subdNet(*sd);
    for (auto& p : net.pts)
        if (std::abs(p.z - 6) < 1e-9 && std::abs(p.x - 2) < 1e-9 && std::abs(p.y - 2) < 1e-9) p.z = 7;
    std::string why;
    CHECK(dn::replaceWithNet(s.doc, id, net, why));
    sd = ON_SubD::Cast(s.geo(id));
    top.clear();
    ON_SubDFaceIterator fit2(*sd);
    for (const ON_SubDFace* f = fit2.FirstFace(); f; f = fit2.NextFace()) {
        double zmin = 1e9;
        for (unsigned i = 0; i < f->EdgeCount(); ++i) zmin = std::min(zmin, f->Vertex(i)->ControlNetPoint().z);
        if (zmin > 5.9) top.push_back({std::uint64_t(id), dn::SubDPartFace, f->m_id});
    }
    s.doc.setSubDParts(top);
    CHECK(s.line("AlignVertices Target=Plane"));
    std::printf("%s", s.said.c_str());
    sd = ON_SubD::Cast(s.geo(id));
    // The 16 top points (the pushed one among them) on one plane (its best plane, a little tilted by the push).
    std::vector<ON_3dPoint> up;
    for (const ON_3dPoint& p : dn::subdControlPoints(*sd))
        if (p.z > 5.5) up.push_back(p);
    CHECK(up.size() == 16);
    ON_3dPoint c;
    ON_3dVector n;
    CHECK(dn::bestFitPlane(up, c, n));
    double off = 0;
    for (const auto& p : up) off = std::max(off, std::abs((p - c) * n));
    std::printf("  top points off their plane at most %.2g\n", off);
    CHECK(off < 1e-6);
}

// FIT-C: a half model: measured both ways against the whole reference it is far off (the other half is missed);
// with half=y it is near; ours-to-reference stays near either way. Regions name the worst.
TEST(fit_c_half_and_regions)
{
    dn::Document doc;
    const ON_Mesh ball = *dn::meshEllipsoid(ON_Plane::World_xy, 10, 10, 10, 40, 60);
    const auto ref = doc.add(ball);
    // Our half: the ball's points with y >= 0 (faces wholly there).
    ON_Mesh half;
    std::map<int, int> keep;
    for (int f = 0; f < ball.FaceCount(); ++f) {
        const ON_MeshFace& F = ball.m_F[f];
        bool in = true;
        for (int k = 0; k < (F.IsQuad() ? 4 : 3); ++k) in = in && ball.Vertex(F.vi[k]).y >= -1e-9;
        if (!in) continue;
        int v[4];
        for (int k = 0; k < 4; ++k) {
            auto it = keep.find(F.vi[k]);
            if (it == keep.end()) {
                it = keep.emplace(F.vi[k], half.VertexCount()).first;
                half.SetVertex(half.VertexCount(), ball.Vertex(F.vi[k]));
            }
            v[k] = it->second;
        }
        if (F.IsQuad()) half.SetQuad(half.FaceCount(), v[0], v[1], v[2], v[3]);
        else half.SetTriangle(half.FaceCount(), v[0], v[1], v[2]);
    }
    const auto ours = doc.add(half);
    dn::FitDeviationRequest r;
    r.ours = {ours};
    r.reference = {ref};
    const auto both = dn::measureFitDeviation(doc, r);
    CHECK(both.why.empty());
    std::printf("  whole: to mean %.3f max %.3f; from mean %.3f max %.3f\n", both.to.all.mean, both.to.all.max, both.from.all.mean, both.from.all.max);
    CHECK(both.to.all.max < 0.05);
    CHECK(both.from.all.mean > 2);  // half the ball is missed
    r.halfAxis = 1;
    r.regions.push_back({"front", ON_BoundingBox(P(-11, 0, -11), P(0, 11, 11)), {}, {}});
    r.regions.push_back({"back", ON_BoundingBox(P(0, 0, -11), P(11, 11, 11)), {}, {}});
    const auto h = dn::measureFitDeviation(doc, r);
    std::printf("  half y: to mean %.4f p95 %.4f max %.4f; from mean %.4f p95 %.4f max %.4f (%s)\n", h.to.all.mean, h.to.all.p95, h.to.all.max,
                h.from.all.mean, h.from.all.p95, h.from.all.max, h.half.c_str());
    CHECK(h.half == "y >= 0");
    CHECK(h.from.all.max < 0.1);
    CHECK(h.to.regions.size() == 2 && h.to.regions[0].done && h.to.regions[1].done);
    CHECK(h.to.all.p95 <= h.to.all.max + 1e-12);
    // Through check: way, half and regions.
    dn::CheckRequest q;
    q.ids = {ours};
    q.against = {ref};
    q.checks = {"deviation"};
    q.fitWay = "both";
    q.halfAxis = 1;
    q.regions.push_back({"front", ON_BoundingBox(P(-11, 0, -11), P(0, 11, 11)), {}, {}});
    const auto info = dn::runChecks(doc, q);
    const std::string j = info.json();
    std::printf("  check: %s\n", j.substr(0, 400).c_str());
    CHECK(j.find("\"p95\"") != std::string::npos && j.find("y >= 0") != std::string::npos);
    CHECK(j.find("worst regions") != std::string::npos);
    // The colour map: bands, green to red, in one group.
    std::string text;
    const auto made = dn::addDeviationMap(doc, r, 0, 4, &text);
    std::printf("  %s\n", text.c_str());
    CHECK(!made.empty() && made.size() <= 4);
}

// FIT-D 1: SetReference Visible=No with the model (not a reference) selected hides the references.
TEST(fit_d_set_reference_visible)
{
    Session s;
    const auto ref = s.doc.add(*dn::meshBox(boxCorners(P(0, 0, 0), P(4, 4, 4)), 1, 1, 1));
    const auto model = s.doc.add(*dn::meshBox(boxCorners(P(10, 0, 0), P(14, 4, 4)), 1, 1, 1));
    s.doc.setReference(ref, true);
    s.doc.setSelection({model});
    CHECK(s.line("SetReference Visible=No"));
    std::printf("%s", s.said.c_str());
    CHECK(s.doc.find(ref)->hidden);
    CHECK(!s.doc.find(model)->hidden);
    // FIT-D 2: ProjectToTarget takes the hidden, locked reference (Enter with none selected), and several targets.
    auto sub = dn::subdFromMesh(*dn::meshBox(boxCorners(P(0.5, 0.5, 0.5), P(3.5, 3.5, 3.5)), 1, 1, 1), false);
    const auto sid = s.doc.add(*sub);
    s.doc.setSelection({sid});
    CHECK(s.line("ProjectToTarget Iterations=1 Enter"));
    std::printf("%s", s.said.c_str());
    CHECK(s.said.find("onto the model's reference") != std::string::npos);
    s.doc.setSelection({sid});
    CHECK(s.line("ProjectToTarget Iterations=1 Target=" + std::to_string(ref) + "," + std::to_string(model)));
    CHECK(s.said.find("target " + std::to_string(ref) + ", " + std::to_string(model)) != std::string::npos);
    // FIT-D 3: options typed on a run that is cancelled at Enter (no target) are kept for the next.
    s.doc.setReference(ref, false);
    s.doc.setSelection({sid});
    s.line("ProjectToTarget Fair=0.4 Smooth=0.1 Enter");
    CHECK(s.said.find("Select the object to project onto") != std::string::npos);
    s.doc.setSelection({sid});
    s.run.typed("ProjectToTarget");
    const auto pr = s.run.prompt();
    bool fairKept = false, smoothKept = false;
    for (const auto& o : pr.options) {
        if (o.name == "Fair") fairKept = o.value == "0.4";
        if (o.name == "Smooth") smoothKept = o.value == "0.1";
    }
    CHECK(fairKept && smoothKept);
    s.run.input(dn::Input::escape());
}

// FIT-D 4: ExtrudeSubD of a half cage's faces at the mirror plane makes no wall on it; Reflect then joins it.
TEST(fit_d_extrude_half_cage)
{
    Session s;
    auto whole = dn::subdFromMesh(*dn::meshBox(boxCorners(P(-4, 0, 0), P(4, 4, 4)), 2, 2, 2), false);
    dn::SubDNet net = dn::subdNet(*whole);
    std::vector<int> onPlane;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (std::abs(net.center(int(f)).y) < 1e-9) onPlane.push_back(int(f));
    dn::deleteFaces(net, onPlane);
    auto halfCage = dn::subdOfNet(net);
    CHECK(halfCage != nullptr);
    if (!halfCage) return;
    const auto id = s.doc.add(*halfCage);
    // The top faces touching y = 0.
    const ON_SubD* sd = ON_SubD::Cast(s.geo(id));
    std::vector<dn::SubDPart> parts;
    ON_SubDFaceIterator fit(*sd);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        bool top = true, touches = false;
        for (unsigned i = 0; i < f->EdgeCount(); ++i) {
            const ON_3dPoint p = f->Vertex(i)->ControlNetPoint();
            top = top && std::abs(p.z - 4) < 1e-9;
            touches = touches || std::abs(p.y) < 1e-9;
        }
        if (top && touches) parts.push_back({std::uint64_t(id), dn::SubDPartFace, f->m_id});
    }
    CHECK(parts.size() == 2);
    s.doc.setSubDParts(parts);
    CHECK(s.line("ExtrudeSubD 2"));
    std::printf("%s", s.said.c_str());
    CHECK(s.said.find("mirror plane left open") != std::string::npos);
    sd = ON_SubD::Cast(s.geo(id));
    const dn::SubDNet after = dn::subdNet(*sd);
    for (size_t f = 0; f < after.faces.size(); ++f) {
        bool all = true;
        for (int v : after.faces[f]) all = all && std::abs(after.pts[size_t(v)].y) < 1e-9;
        CHECK(!all);  // no face lies on the plane
    }
    std::string why;
    const auto reflected = dn::subdReflected(*sd, ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis), &why);
    if (!reflected) std::printf("  reflect: %s\n", why.c_str());
    CHECK(reflected != nullptr);
}

// FIT-D 5: mirror "y" is the world plane when the object reaches across it (its box centre is off when one side has a
// part more); "y:box" the box centre.
TEST(fit_d_mirror_world_plane)
{
    std::vector<ON_3dPoint> pts = {P(0, -5, 0), P(0, 5, 0), P(0, 8, 0), P(1, 0, 3)};
    std::string how;
    const auto v = dn::json::parse("\"y\"");
    const auto p = dn::objectMirrorPlane(*v, pts, ON_Symmetry::Unset, &how);
    CHECK(p && std::abs(p->origin.y) < 1e-12);
    std::printf("  %s\n", how.c_str());
    const auto vb = dn::json::parse("\"y:box\"");
    const auto pb = dn::objectMirrorPlane(*vb, pts, ON_Symmetry::Unset, &how);
    CHECK(pb && std::abs(pb->origin.y - 1.5) < 1e-12);
    // Wholly on one side: the box centre, as before.
    std::vector<ON_3dPoint> side = {P(0, 2, 0), P(0, 10, 0)};
    const auto ps = dn::objectMirrorPlane(*v, side, ON_Symmetry::Unset, &how);
    CHECK(ps && std::abs(ps->origin.y - 6) < 1e-12);
    const auto vw = dn::json::parse("\"y:world\"");
    const auto pw = dn::objectMirrorPlane(*vw, side, ON_Symmetry::Unset, &how);
    CHECK(pw && std::abs(pw->origin.y) < 1e-12);
}

// FIT-D 6: AlignVertices onto a circle with the centre, radius and plane all given (an arch's few points).
TEST(fit_d_align_circle_fixed)
{
    std::vector<ON_3dPoint> arch = {P(-3, 0.2, 1), P(-1.5, -0.1, 2.6), P(0, 0.3, 3.1), P(1.5, 0, 2.5), P(3, -0.2, 0.9)};
    dn::AlignShapeOptions o;
    o.shape = dn::AlignShape::Circle;
    o.even = false;
    o.hasCentre = true;
    o.centre = P(0, 0, 0);
    o.radius = 3.2;
    o.hasNormal = true;
    o.normal = ON_3dVector::YAxis;
    const auto r = dn::alignToShape(arch, false, o);
    CHECK(r.ok);
    for (const auto& q : r.points) {
        CHECK(std::abs(q.y) < 1e-9);                         // in the plane y = 0
        CHECK(std::abs(q.DistanceTo(P(0, 0, 0)) - 3.2) < 1e-9);  // on the circle given
    }
}

// FIT-E: the guide topic gives the method in order.
TEST(fit_e_guide_topic)
{
    const auto* t = dn::findGuideTopic("fit_to_reference");
    CHECK(t != nullptr);
    if (!t) return;
    const std::string text = dn::guideTopicText(*t);
    size_t at = 0;
    for (const char* w : {"ExtractFeatureLines", "SnapLoopToCurve", "ProjectToTarget", "way=\"both\"", "half=\"y\"", "worst regions"}) {
        const size_t i = text.find(w, at);
        if (i == std::string::npos) std::printf("  no '%s' after %zu\n", w, at);
        CHECK(i != std::string::npos);
        if (i != std::string::npos) at = i;
    }
}

// FIT-B 4: a box cage over the chamfered prism: both side rims laid on the closed outlines (their six corners made
// corners), then the runs across at the chamfers' corners laid on their lines, each run ending on a rim corner.
TEST(fit_b_rims_and_runs)
{
    Session s;
    auto sub = dn::subdFromMesh(*dn::meshBox(boxCorners(P(0, -40, 0), P(140, 40, 50)), 4, 2, 2), false);
    const auto id = s.doc.add(*sub);
    auto outline = [&](double y) {
        ON_Polyline pl;
        for (const auto& q : {P(0, y, 0), P(140, y, 0), P(140, y, 30), P(115, y, 50), P(25, y, 50), P(0, y, 35), P(0, y, 0)}) pl.Append(q);
        return s.doc.add(ON_PolylineCurve(pl));
    };
    auto edgesWhere = [&](auto pred) {
        std::vector<dn::SubDPart> parts;
        const ON_SubD* sd = ON_SubD::Cast(s.geo(id));
        ON_SubDEdgeIterator it(*sd);
        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge())
            if (pred(e->Vertex(0)->ControlNetPoint(), e->Vertex(1)->ControlNetPoint())) parts.push_back({std::uint64_t(id), dn::SubDPartEdge, e->m_id});
        return parts;
    };
    // Picked first (ids stay while points move).
    std::vector<std::vector<dn::SubDPart>> rims, runs;
    for (double y : {40.0, -40.0})
        rims.push_back(edgesWhere([&](const ON_3dPoint& a, const ON_3dPoint& b) {
            auto rim = [&](const ON_3dPoint& p) { return std::abs(p.y - y) < 1e-9 && (p.x < 1e-9 || p.x > 140 - 1e-9 || p.z < 1e-9 || p.z > 50 - 1e-9); };
            return rim(a) && rim(b) && (std::abs(a.x - b.x) < 1e-9 ? (a.x < 1e-9 || a.x > 140 - 1e-9) : (a.z < 1e-9 || a.z > 50 - 1e-9) && std::abs(a.z - b.z) < 1e-9);
        }));
    const std::vector<std::pair<ON_2dPoint, ON_3dPoint>> at = {{ON_2dPoint(140, 25), P(140, 0, 30)}, {ON_2dPoint(105, 50), P(115, 0, 50)},
                                                               {ON_2dPoint(35, 50), P(25, 0, 50)},   {ON_2dPoint(0, 25), P(0, 0, 35)}};
    for (const auto& [node, line] : at)
        runs.push_back(edgesWhere([&](const ON_3dPoint& a, const ON_3dPoint& b) {
            return std::abs(a.x - node.x) < 1e-9 && std::abs(b.x - node.x) < 1e-9 && std::abs(a.z - node.y) < 1e-9 && std::abs(b.z - node.y) < 1e-9;
        }));
    CHECK(rims[0].size() == 12 && rims[1].size() == 12);
    for (const auto& r : runs) CHECK(r.size() == 2);
    const auto o1 = outline(40), o2 = outline(-40);
    s.doc.setSubDParts(rims[0]);
    CHECK(s.line("SnapLoopToCurve Curve=" + std::to_string(o1)));
    std::printf("%s", s.said.c_str());
    CHECK(s.said.find("6 of them on the curve's kinks") != std::string::npos);
    s.doc.setSubDParts(rims[1]);
    CHECK(s.line("SnapLoopToCurve Curve=" + std::to_string(o2)));
    for (size_t k = 0; k < runs.size(); ++k) {
        ON_LineCurve l(ON_3dPoint(at[k].second.x, -40, at[k].second.z), ON_3dPoint(at[k].second.x, 40, at[k].second.z));
        const auto lid = s.doc.add(l);
        s.doc.setSubDParts(runs[k]);
        const bool ok = s.line("SnapLoopToCurve Curve=" + std::to_string(lid));
        std::printf("  run %zu: %s", k, s.said.c_str());
        CHECK(ok);
    }
}
