// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 35 (docs/commands/ai_freeform.md §6 "第 35 批修补"): the program issues batch 34F found, each fixed or measured.
//   groove   a parting line round a sharp-cornered box joins (small and at 40000 mm, quickly)
//   wall     check wall on a thin OffsetSrf shell: no rays running along the shell from its narrow rim
//   mirror   select_parts mirror="x" about the object's own middle (or its Symmetry plane), not the world origin
//   thicken  a group's layer grows outward by default, and evenly on a coarse cage's whole roof
//   ToNURBS  a SubD's NURBS form G1 at its extraordinary points
//   blend    BlendEdge round a G2 tower top: the blends meeting at the corners G2 too
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveCorners.h"
#include "core/Document.h"
#include "core/FilletEdge.h"
#include "core/HardSurface.h"
#include "core/Meshing.h"
#include "core/ModelCheck.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/SubDSymmetry.h"
#include "core/SurfaceQuality.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

std::unique_ptr<ON_Curve> rectangle(double x0, double y0, double x1, double y1, double z)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z), P(x0, y0, z)}) pl.Append(p);
    return std::make_unique<ON_PolylineCurve>(pl);
}

double seconds(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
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
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    const dn::Object& last() const { return doc.objects().back(); }
    void selectOnly(dn::ObjectId id)
    {
        doc.clearSelection();
        doc.select(id);
    }
};

std::vector<int> pick(const dn::Object& o, dn::PartKind k, const std::string& w)
{
    const auto t = dn::partTopo(o);
    std::string why;
    const auto v = dn::json::parse(w);
    const auto got = dn::partsWhere(*t, k, v ? *v : dn::json::Value(), &why);
    if (!got) std::printf("  where %s: %s\n", w.c_str(), why.c_str());
    return got ? *got : std::vector<int>{};
}

}  // namespace

// 34F issue 2: a groove round a sharp-cornered box. Before: "could not be joined into a closed solid" (40 x 24 x 12) and
// over 90 s at 40000 x 24000 x 12000. Now cut as a flat ring: closed, sharp inside corners, measured, quick.
TEST(b35_groove_round_sharp_box)
{
    for (const double k : {1.0, 1000.0}) {
        auto body = box(0, 0, 0, 40 * k, 24 * k, 12 * k);
        auto path = rectangle(0, 0, 40 * k, 24 * k, 6 * k);
        dn::GrooveOptions o;
        o.width = (k == 1 ? 2 : 300), o.depth = (k == 1 ? 1 : 150);
        const auto t0 = std::chrono::steady_clock::now();
        const dn::GrooveResult r = dn::cutGroove(*body, *path, o, 0.001);
        const double took = seconds(t0);
        CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid());
        if (!r.brep) {
            std::printf("  box x%g: %s (%.2f s)\n", k, r.why.c_str(), took);
            continue;
        }
        const double v0 = 40 * 24 * 12 * k * k * k, v = dn::meshVolume(*r.brep);
        // The ring's volume: the outline 2 (40 + 24) long less the depth at each corner's inside, times width x depth.
        const double cut = o.width * ((40 * k * 24 * k) - (40 * k - 2 * o.depth) * (24 * k - 2 * o.depth));
        std::printf("  box x%g: %s; volume %.6g (cut %.6g, expected %.6g), %d faces, %.2f s\n", k, r.text().c_str(), v, v0 - v, cut,
                    r.brep->m_F.Count(), took);
        CHECK(std::abs((v0 - v) - cut) < 1e-4 * cut);
        CHECK(r.facesCrossed == 4);
        CHECK(r.stationsCut == 12);
        CHECK(std::abs(r.widthMin - o.width) < 0.01 * o.width && std::abs(r.widthMax - o.width) < 0.01 * o.width);
        CHECK(std::abs(r.depthMin - o.depth) < 0.01 * o.depth && std::abs(r.depthMax - o.depth) < 0.01 * o.depth);
        CHECK(took < testing::loadScaled(15));
        // Sharp corners: every face of the result flat (the ring's walls and floor too).
        int flat = 0;
        for (int f = 0; f < r.brep->m_F.Count(); ++f) flat += r.brep->m_F[f].IsPlanar(nullptr, 1e-6) ? 1 : 0;
        CHECK(flat == r.brep->m_F.Count());
    }
    // Lips chamfered on the small one (DNURBS's own or OCCT's kernel, whichever is set up; the command says if neither).
    auto body = box(0, 0, 0, 40, 24, 12);
    auto path = rectangle(0, 0, 40, 24, 6);
    dn::GrooveOptions o;
    o.width = 2, o.depth = 1, o.lips = dn::EdgeFinish::Chamfer, o.lipSize = 0.2;
    const dn::GrooveResult r = dn::cutGroove(*body, *path, o, 0.001);
    std::printf("  chamfered lips: %s%s\n", r.brep ? r.text().c_str() : "", r.why.c_str());
    CHECK(r.lipEdges == 8);
}

// 34F issue 5: check wall on a thin shell made by OffsetSrf Solid=Yes (the a_fluid_08 saddle, 250 thick): before,
// thinnest 160, thickest 24099 (rays from the narrow rim faces ran along the shell). Now 250-ish both ways.
TEST(b35_wall_thin_offset_shell)
{
    Session s;
    CHECK(s.line("SrfPt 0,0,3000 24000,0,9000 24000,24000,3000 0,24000,9000"));
    const dn::ObjectId srf = s.last().id;
    s.selectOnly(srf);
    CHECK(s.line("OffsetSrf Solid=Yes 250"));
    const dn::Object* shell = nullptr;
    for (const auto& o : s.doc.objects())
        if (o.id != srf && ON_Brep::Cast(o.geometry.get()) && ON_Brep::Cast(o.geometry.get())->IsSolid()) shell = &o;
    CHECK(shell != nullptr);
    if (!shell) return;
    const dn::WallResult w = dn::thinnestWall(shell->geometry, 0);
    std::printf("  saddle shell 250: thinnest %.1f at %g,%g,%g to %g,%g,%g, thickest %.1f, mean %.1f (%zu samples)\n", w.thinnest, w.at.x, w.at.y, w.at.z, w.across.x, w.across.y, w.across.z, w.thickest, w.mean, w.samples);
    CHECK(w.measured);
    CHECK(w.thinnest >= 230 && w.thinnest <= 251);
    CHECK(w.thickest <= 275);
    CHECK(std::abs(w.mean - 250) <= 5);
    // A plain box keeps its wall (rays across, not along).
    auto b = std::shared_ptr<const ON_Geometry>(box(0, 0, 0, 100, 60, 40).release());
    const dn::WallResult wb = dn::thinnestWall(b, 0);
    std::printf("  box 100 x 60 x 40: thinnest %.2f, thickest %.2f\n", wb.thinnest, wb.thickest);
    CHECK(wb.measured && std::abs(wb.thinnest - 40) < 0.01 && std::abs(wb.thickest - 100) < 0.01);
}

// 34F issue 6: mirror partners about the object's own middle. A SubD from 0,0,0 to 12000,9000,6000: "x" is the plane
// x = 6000 (it was the world's x = 0, where no partner is); with a Symmetry setting, its plane.
TEST(b35_mirror_about_the_objects_middle)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 12000,9000,0 6000"));
    const dn::Object& o = s.last();
    const auto t = dn::partTopo(o);
    CHECK(t.has_value());
    if (!t) return;
    std::string how;
    const auto v = dn::json::parse("\"x\"");
    const auto plane = dn::objectMirrorPlane(*v, t->pts, ON_Symmetry::Unset, &how);
    CHECK(plane && std::abs(plane->origin.x - 6000) < 1e-6 && std::abs(plane->zaxis.x) > 0.999);
    std::printf("  plane: %s\n", how.c_str());
    CHECK(how.find("X = 6000") != std::string::npos);
    // The middle upper face on the east side has its partner on the west side.
    const auto east = pick(o, dn::PartKind::Face, R"({"normal": [1, 0, 0], "box": {"min": [11000, 3000, 3000], "max": [13000, 6000, 6000]}})");
    CHECK(east.size() == 1);
    const auto partners = dn::mirrorPartners(*t, dn::PartKind::Face, east, *plane, 1e-4 * t->size);
    CHECK(partners.size() == 1 && partners[0] >= 0);
    if (!partners.empty() && partners[0] >= 0) CHECK(t->faceCentre[size_t(partners[0])].x < 100);
    // The world plane finds none (what select_parts did before).
    const auto none = dn::mirrorPartners(*t, dn::PartKind::Face, east, ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis), 1e-4 * t->size);
    CHECK(none.size() == 1 && none[0] < 0);
    // A Symmetry setting's plane wins (here x = 5000 on purpose).
    ON_PlaneEquation e;
    e.Create(P(5000, 0, 0), ON_3dVector::XAxis);
    const ON_Symmetry sym = ON_Symmetry::CreateReflectSymmetry(e, ON_Symmetry::Coordinates::Object);
    const auto p2 = dn::objectMirrorPlane(*v, t->pts, sym, &how);
    CHECK(p2 && std::abs(p2->origin.x - 5000) < 1e-6);
    CHECK(how.find("Symmetry plane X = 5000") != std::string::npos);
    // A plane given is used as it is.
    const auto given = dn::json::parse(R"({"origin": [1, 2, 3], "normal": [0, 1, 0]})");
    const auto p3 = dn::objectMirrorPlane(*given, t->pts, sym, &how);
    CHECK(p3 && std::abs(p3->origin.y - 2) < 1e-9 && std::abs(p3->zaxis.y - 1) < 1e-9);
}

// 34F issue 4: a coarse cage's whole roof thickened 400 outward (a_org_05): only the roof changes and the layer is even
// to within a quarter of the thickness (it measured 38 to 582 before), and grows the box up by about the thickness.
TEST(b35_thicken_coarse_roof_even)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 12000,9000,0 6000"));
    const dn::Object& o = s.last();
    const ON_SubD& sd = *ON_SubD::Cast(o.geometry.get());
    const auto roof = pick(o, dn::PartKind::Face, R"({"z": 6000})");
    CHECK(roof.size() == 9);
    dn::SubDNet net = dn::subdNet(sd);
    dn::OffsetMeasure m;
    std::string why;
    const auto sides = dn::thickenFaces(net, sd, roof, 400, &m, &why);
    std::printf("  roof 400 out: %zu side faces, %s, fit miss %g %s\n", sides.size(), m.text().c_str(), m.fitMiss, why.c_str());
    CHECK(sides.size() == 12);
    CHECK(m.min >= 300 && m.max <= 500);
    CHECK(std::abs(m.mean - 400) <= 30);
    auto made = dn::subdOfNet(net, &sd, &why);
    CHECK(made && made->IsSolid());
    if (made) {
        // A symmetric cage and region stay symmetric (about x = 6000 and y = 4500).
        const auto pts = dn::subdControlPoints(*made);
        for (const ON_Plane& pl : {ON_Plane(P(6000, 0, 0), ON_3dVector::XAxis), ON_Plane(P(0, 4500, 0), ON_3dVector::YAxis)}) {
            const dn::SymmetryReport rep = dn::symmetryOf(pts, pl, 1e-3);
            std::printf("  symmetry: %s\n", rep.text().c_str());
            CHECK(rep.worst < 1);
        }
    }
    if (made) {
        const ON_BoundingBox b0 = dn::subdSurfaceMesh(sd, 2).BoundingBox(), b1 = dn::subdSurfaceMesh(*made, 2).BoundingBox();
        std::printf("  height %.1f -> %.1f\n", b0.Diagonal().z, b1.Diagonal().z);
        CHECK(b1.Diagonal().z - b0.Diagonal().z > 300 && b1.Diagonal().z - b0.Diagonal().z < 500);
    }
}

// The distance from p to the nearest triangle of a mesh (brute force; the meshes here are small).
double toMesh(const ON_Mesh& m, const ON_3dPoint& p)
{
    double best = 1e300;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        for (int t = 0; t < (F.IsQuad() ? 2 : 1); ++t) {
            const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[t + 1]), c = m.Vertex(F.vi[t + 2]);
            // Closest point on the triangle by its regions.
            const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
            const double d1 = ab * ap, d2 = ac * ap;
            ON_3dPoint q;
            const ON_3dVector bp = p - b;
            const double d3 = ab * bp, d4 = ac * bp;
            const ON_3dVector cp = p - c;
            const double d5 = ab * cp, d6 = ac * cp;
            const double vc = d1 * d4 - d3 * d2, vb = d5 * d2 - d1 * d6, va = d3 * d6 - d5 * d4;
            if (d1 <= 0 && d2 <= 0) q = a;
            else if (d3 >= 0 && d4 <= d3) q = b;
            else if (vc <= 0 && d1 >= 0 && d3 <= 0) q = a + (d1 / (d1 - d3)) * ab;
            else if (d6 >= 0 && d5 <= d6) q = c;
            else if (vb <= 0 && d2 >= 0 && d6 <= 0) q = a + (d2 / (d2 - d6)) * ac;
            else if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) q = b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
            else {
                const double den = 1 / (va + vb + vc);
                q = a + (vb * den) * ab + (vc * den) * ac;
            }
            best = std::min(best, p.DistanceTo(q));
        }
    }
    return best;
}

// 34F issue 3: a SubD's NURBS form (ToNURBS) at its extraordinary points. Before: a SubDBox's 24 seams at its 8 corners
// G0 (6.7 deg); the patches round an extraordinary point now share its tangent plane. Also a finer box, a cage from
// blocks (points with 3 and 5 edges) and one with a crease; and the NURBS form still lies on the smooth surface.
TEST(b35_subd_nurbs_continuity)
{
    Session s;
    for (const char* line : {"SubDBox XFaces=2 YFaces=2 ZFaces=2 -3000,-3000,0 3000,3000,0 4000",
                             "SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 12000,9000,0 6000"}) {
        CHECK(s.line(line));
        const dn::Object& o = s.last();
        const ON_SubD& sd = *ON_SubD::Cast(o.geometry.get());
        const auto t0 = std::chrono::steady_clock::now();
        const dn::SubDNurbsContinuity c = dn::subdNurbsContinuity(o.geometry, 0.001);
        std::printf("  %s: %s (%.2f s)\n", line, c.text().c_str(), seconds(t0));
        CHECK(c.measured && c.seams > 0);
        CHECK(c.g0 == 0 && c.gap == 0);
        CHECK(c.worstAngle < 2);
        CHECK(seconds(t0) < testing::loadScaled(5));
        auto b = dn::subdToBrep(sd, 0.001);
        CHECK(b && b->IsSolid());
        if (!b) continue;
        const ON_Mesh lim = dn::subdSurfaceMesh(sd, 4);
        const double size = sd.BoundingBox().Diagonal().Length();
        double worst = 0;
        for (int f = 0; f < b->m_F.Count(); ++f)
            for (double u : {0.0, 0.1, 0.25, 0.5, 0.9})
                for (double v : {0.0, 0.1, 0.25, 0.5, 0.9}) {
                    const ON_BrepFace& F = b->m_F[f];
                    worst = std::max(worst, toMesh(lim, F.PointAt(F.Domain(0).ParameterAt(u), F.Domain(1).ParameterAt(v))));
                }
        std::printf("    off the smooth surface (its level-4 mesh): at most %.3g (%.2g of the size)\n", worst, worst / size);
        CHECK(worst < 2e-3 * size);
    }
    // A cage from blocks: an L of two boxes (points with 3 and 5 edges).
    std::vector<dn::Block> blocks(2);
    blocks[0].box = ON_BoundingBox(P(0, 0, 0), P(16000, 6000, 5000));
    blocks[1].box = ON_BoundingBox(P(0, 6000, 0), P(6000, 14000, 5000));
    std::string why;
    const dn::SubDNet net = dn::blocksNet(blocks, 2, &why);
    auto cage = dn::subdOfNet(net, nullptr, &why);
    CHECK(cage != nullptr);
    if (cage) {
        std::shared_ptr<const ON_Geometry> g(cage.release());
        const dn::SubDNurbsContinuity c = dn::subdNurbsContinuity(g, 0.001);
        std::printf("  L cage from blocks: %s\n", c.text().c_str());
        // The point with 5 edges at the L's inner top corner: G1 at the point, just over the 2 deg G1 limit on two seams
        // next to it (the patches' first spans cannot all be made C1 round it).
        CHECK(c.measured && c.g0 <= 2 && c.gap == 0 && c.worstAngle < 2.5);
    }
}

// 34F issue 7: BlendEdge round the top of a tower whose plan corners are G2 (FilletCorners Continuity=Curvature): the
// blends meet the sides and the roof G2; where two blends meet (over a joint of the plan) they were G1 (8 seams,
// curvature 100 % apart).
TEST(b35_blend_edge_round_g2_tower_top)
{
    Session s;
    // The plan made with the core call (FilletCorners' Continuity option is remembered: other tests expect arcs).
    auto rect = rectangle(0, 0, 30000, 20000, 0);
    const dn::CornersResult plan = dn::filletCorners(*rect, 5000, 0.001, ON_PI / 180, true);
    CHECK(plan.curve && plan.filleted == 4);
    if (!plan.curve) return;
    s.selectOnly(s.doc.add(*plan.curve));
    CHECK(s.line("ExtrudeCrv Solid=Yes DeleteInput=Yes 40000"));
    const ON_Brep* b = ON_Brep::Cast(s.last().geometry.get());
    CHECK(b && b->IsSolid());
    if (!b) return;
    std::vector<int> top;
    for (int e = 0; e < b->m_E.Count(); ++e)
        if (std::abs(b->m_E[e].PointAt(b->m_E[e].Domain().Mid()).z - 40000) < 1e-6) top.push_back(e);
    CHECK(top.size() == 8);
    const auto t0 = std::chrono::steady_clock::now();
    const dn::FilletResult r = dn::blendEdges(*b, top, 1500, 0.001);
    CHECK(r.brep && r.brep->IsSolid() && r.failed.empty());
    if (!r.brep) return;
    dn::QualityLimits lim;
    lim.distance = 0.01;
    lim.size = r.brep->BoundingBox().Diagonal().Length();
    int g2 = 0, g1 = 0, g0 = 0;
    for (const auto& q : dn::polysurfaceSeams(*r.brep, lim)) {
        if (q.open || !q.measured) continue;
        (q.level == "G2" ? g2 : q.level == "G1" ? g1 : g0)++;
        if (q.level == "G1")
            std::printf("    G1 seam %d: angle %.3g, curvature %.3g apart (radii %.6g / %.6g) at %g,%g,%g\n", q.edge, q.angle, q.curvature, q.radiusA,
                        q.radiusB, q.curvatureAt.x, q.curvatureAt.y, q.curvatureAt.z);
    }
    std::printf("  tower top blended 1500: %d G2, %d G1, %d G0 (%.2f s)\n", g2, g1, g0, seconds(t0));
    CHECK(g2 >= 24 && g0 == 8);
    // Not made G2 (see the card): the 8 seams where strips meet are flat on one side against a radius of 3e7 .. 1e8 on
    // the other (the fit's own bend; the plan's curvature is 0 at the joint). check continuity now says so.
    CHECK(g1 <= 8);
    int nearFlat = 0;
    for (const auto& q : dn::polysurfaceSeams(*r.brep, lim))
        if (q.measured && q.level == "G1" && (q.radiusA == 0 || q.radiusA > 100 * lim.size) && (q.radiusB == 0 || q.radiusB > 100 * lim.size)) ++nearFlat;
    CHECK(nearFlat == g1);
    const dn::ObjectId id = s.doc.add(*r.brep);
    const auto lines = dn::qualityLines(s.doc, {id}, {}, "continuity");
    CHECK(lines.size() == 1);
    if (!lines.empty()) std::printf("  %s\n", lines[0].c_str());
    // Card 36B: the strips now meet G2 (tests/test_batch36b.cpp), so there are no nearly-flat G1 seams left to explain.
    CHECK(!lines.empty() && (g1 == 0 ? lines[0].find("0 G1") != std::string::npos : lines[0].find("nearly flat on both sides") != std::string::npos));
}
