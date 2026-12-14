// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 34B (docs/commands/ai_freeform.md, 曲面建筑): what intent's free-form ops run, through the commands themselves.
// The envelope (three G2 sections and a path swept into one smooth side and capped: a closed shell, G1 / G2 measured
// across every knot line here, as card 34A's check continuity will later); the 33E loft-and-cap hang (sections chained
// from lines and blends); floors by Contour + ExtrudeCrv in seconds; Panelize on a double-curved surface (panels within
// the size range, warp, flat panels, types); UnrollSrf's cut sizes; Cylinder with a two-point axis; BooleanIntersection
// DeleteInput=No; the words find_commands maps to the ops; the floor levels and the rebuild search.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "core/Blend.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/IntentFreeform.h"
#include "core/Loft.h"
#include "core/Meshing.h"
#include "core/Rebuild.h"
#include "core/SurfacePanels.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

double secondsSince(std::chrono::steady_clock::time_point t0)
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
    // One line as the command line (and run_command) plays it: the command, its options Name=Value and its inputs.
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    std::vector<dn::ObjectId> ids() const
    {
        std::vector<dn::ObjectId> out;
        for (const auto& o : doc.objects()) out.push_back(o.id);
        return out;
    }
    std::vector<dn::ObjectId> newSince(const std::vector<dn::ObjectId>& before) const
    {
        std::vector<dn::ObjectId> out;
        for (dn::ObjectId id : ids())
            if (std::find(before.begin(), before.end(), id) == before.end()) out.push_back(id);
        return out;
    }
};

// A plan w x d, its corners rounded curvature-continuously (G2) with blends taking `r` of each side, at height z and
// centred on (cx, cy): four lines and four quintic blends joined, as 33E drew it (Line, BlendCrv Curvature, Join).
std::unique_ptr<ON_PolyCurve> g2Rect(double cx, double cy, double z, double w, double d, double r)
{
    auto at = [&](double x, double y) { return P(cx + x - w / 2, cy + y - d / 2, z); };
    ON_LineCurve l1(at(r, 0), at(w - r, 0)), l2(at(w, r), at(w, d - r)), l3(at(w - r, d), at(r, d)), l4(at(0, d - r), at(0, r));
    const ON_Curve* lines[4] = {&l1, &l2, &l3, &l4};
    auto pc = std::make_unique<ON_PolyCurve>();
    for (int i = 0; i < 4; ++i) {
        pc->Append(lines[i]->DuplicateCurve());
        dn::BlendEnd a{lines[i], true, dn::Continuity::Curvature, 1}, b{lines[(i + 1) % 4], false, dn::Continuity::Curvature, 1};
        std::string why;
        auto bl = dn::blendCurves(a, b, why);
        if (bl) pc->Append(bl.release());
    }
    return pc;
}

// The most the surface's normal turns (radians) and its normal curvature along `dir` jumps (relative) across the
// interior knots of either direction, sampled at several stations along each knot line: 0 and 0 for G2.
void jumpsAcrossKnots(const ON_Surface& s, double& angle, double& curvature)
{
    angle = curvature = 0;
    ON_NurbsSurface ns;
    if (!s.GetNurbForm(ns)) return;
    const double size = std::max(1e-9, ns.BoundingBox().Diagonal().Length());
    for (int dir = 0; dir < 2; ++dir) {
        const ON_Interval d = ns.Domain(dir), o = ns.Domain(1 - dir);
        std::vector<double> knots;
        for (int i = ns.Order(dir) - 1; i < ns.CVCount(dir); ++i) {
            const double k = ns.Knot(dir, i);
            if (k > d.Min() + 1e-9 * d.Length() && k < d.Max() - 1e-9 * d.Length() && (knots.empty() || k > knots.back() + 1e-12)) knots.push_back(k);
        }
        const double e = 1e-7 * d.Length();
        for (double k : knots)
            for (int j = 0; j <= 8; ++j) {
                const double c = o.ParameterAt((j + 0.5) / 9.0);
                ON_3dVector n[2];
                double kap[2];
                for (int side = 0; side < 2; ++side) {
                    const double t = k + (side ? e : -e);
                    ON_3dPoint p;
                    ON_3dVector du, dv, duu, duv, dvv;
                    if (dir == 0) ns.Ev2Der(t, c, p, du, dv, duu, duv, dvv);
                    else ns.Ev2Der(c, t, p, du, dv, duu, duv, dvv);
                    n[side] = ON_CrossProduct(du, dv);
                    n[side].Unitize();
                    const ON_3dVector& d1 = dir == 0 ? du : dv;
                    const ON_3dVector& d2 = dir == 0 ? duu : dvv;
                    kap[side] = (d2 * n[side]) / (d1 * d1);  // normal curvature along dir
                }
                angle = std::max(angle, std::acos(std::clamp(n[0] * n[1], -1.0, 1.0)));
                // Relative to the bending there, or (on the flat stretches) to a radius of the surface's own size.
                const double scale = std::max({std::abs(kap[0]), std::abs(kap[1]), 1.0 / size});
                curvature = std::max(curvature, std::abs(kap[0] - kap[1]) / scale);
            }
    }
}

// A double-curved roof 30000 x 20000: a bicubic patch rising 4000 in the middle, its edges dipping unevenly.
std::unique_ptr<ON_Brep> roof()
{
    ON_NurbsSurface ns(3, false, 4, 4, 5, 5);
    for (int d = 0; d < 2; ++d) {
        const double k[] = {0, 0, 0, 1, 2, 2, 2};
        for (int i = 0; i < 7; ++i) ns.SetKnot(d, i, k[i]);
    }
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) {
            const double x = 30000.0 * i / 4, y = 20000.0 * j / 4;
            const double u = i / 4.0 - 0.5, v = j / 4.0 - 0.5;
            const double z = 4000 * (1 - 2.2 * u * u - 1.6 * v * v) + 600 * u * v;
            ns.SetCV(i, j, P(x, y, z));
        }
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* s = new ON_NurbsSurface(ns);
    if (!b->Create(s)) {
        delete s;
        return nullptr;
    }
    return b;
}

}  // namespace

// Acceptance 3: three sections and a path -> a closed shell, G2 along it (measured here; later check continuity).
TEST(freeform_1_envelope_three_sections_and_a_path_closed_g2_shell)
{
    Session s;
    // Sections of a tower, bottom to top, each a G2-rounded plan (chains of lines and blends, as 33E drew them).
    const dn::ObjectId a = s.doc.add(*g2Rect(0, 0, 0, 30000, 15000, 4000));
    const dn::ObjectId b = s.doc.add(*g2Rect(1500, 500, 20000, 26000, 14000, 4000));
    const dn::ObjectId c = s.doc.add(*g2Rect(2500, 1000, 40000, 18000, 11000, 3500));
    // The path: a gently leaning spine through the sections' middles.
    ON_3dPointArray spine;
    for (const ON_3dPoint& p : {P(0, 0, 0), P(1500, 500, 20000), P(2500, 1000, 40000)}) spine.Append(p);
    std::unique_ptr<ON_NurbsCurve> rail(ON_NurbsCurve::New());
    ON_BezierCurve bz(spine);
    bz.GetNurbForm(*rail);
    const dn::ObjectId path = s.doc.add(*rail);
    // What envelope runs: the chained sections rebuilt (Rebuild Degree=3 DeleteInput=No PointCount=N, the fewest within
    // the deviation), then (three sections along the path) Loft of the copies in order, Cap, Delete the copies. One or two
    // sections are swept along the path instead (Sweep1, below).
    const auto t0 = std::chrono::steady_clock::now();
    s.doc.setSelection({a, b, c});
    auto before = s.ids();
    s.line("Rebuild Degree=3 DeleteInput=No PointCount=32");
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    const auto copies = s.newSince(before);
    CHECK(copies.size() == 3);
    CHECK(s.said.find("Maximum deviation") != std::string::npos);
    s.doc.setSelection(copies);
    before = s.ids();
    s.run.typed("Loft");
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    const auto made = s.newSince(before);
    CHECK(made.size() == 1);
    if (made.size() != 1) return;
    const dn::ObjectId shell = made.front();
    s.doc.setSelection({shell});
    s.run.typed("Cap");
    s.doc.setSelection(copies);
    s.run.typed("Delete");
    const double took = secondsSince(t0);
    const ON_Brep* br = s.brep(shell);
    CHECK(br && br->IsValid() && br->IsSolid());
    CHECK(br && br->m_F.Count() == 3);  // the side and two caps
    std::printf("  envelope: %d faces, solid %d, %.2f s\n", br ? br->m_F.Count() : 0, br ? int(br->IsSolid()) : 0, took);
    CHECK(took < testing::loadScaled(20));
    if (!br) return;
    // The side: one surface, G2 across every knot line both ways (the sections' joins included).
    int side = -1;
    for (int f = 0; f < br->m_F.Count(); ++f)
        if (!br->m_F[f].SurfaceOf()->IsPlanar()) side = f;
    CHECK(side >= 0);
    if (side < 0) return;
    double angle = 0, kjump = 0;
    jumpsAcrossKnots(*br->m_F[side].SurfaceOf(), angle, kjump);
    std::printf("  across knots: normal turns %.2e rad, curvature jumps %.2e (relative)\n", angle, kjump);
    CHECK(angle < 1e-4);   // G1
    CHECK(kjump < 1e-3);   // G2
    CHECK(dn::meshVolume(*br) > 0.5 * 26000 * 13000 * 40000 * 0.8);
    CHECK(s.doc.objects().size() == 5);  // three sections, the path, the shell
}

// 33E's hang (gap 4): four sections chained from lines and G2 blends, lofted and capped, took over 10 minutes.
TEST(freeform_2_loft_and_cap_of_chained_g2_sections_is_quick)
{
    Session s;
    std::vector<dn::ObjectId> secs;
    const double zs[4] = {0, 34000, 38000, 40000}, ws[4] = {1, 0.9, 0.7, 0.4};
    for (int i = 0; i < 4; ++i) secs.push_back(s.doc.add(*g2Rect(15000, 7500, zs[i], 30000 * ws[i], 15000 * ws[i], 4000 * ws[i])));
    const auto t0 = std::chrono::steady_clock::now();
    s.doc.setSelection(secs);
    auto before = s.ids();
    s.run.typed("Loft");
    s.run.input(dn::Input::enter());
    const auto made = s.newSince(before);
    const double loft = secondsSince(t0);
    CHECK(made.size() == 1);
    if (made.size() != 1) return;
    s.doc.setSelection(made);
    s.run.typed("Cap");
    const double all = secondsSince(t0);
    const ON_Brep* b = s.brep(made.front());
    std::printf("  loft %.2f s, loft + cap %.2f s, %d faces, solid %d\n", loft, all, b ? b->m_F.Count() : 0, b ? int(b->IsSolid()) : 0);
    CHECK(b && b->IsSolid());
    CHECK(all < testing::loadScaled(20));
    if (b)
        for (int f = 0; f < b->m_F.Count(); ++f)
            if (const auto* ns = ON_NurbsSurface::Cast(b->m_F[f].SurfaceOf())) CHECK(ns->CVCount(0) * ns->CVCount(1) < 20000);
}

// floors: Contour every storey + ExtrudeCrv down: seconds; each slab's area from its volume over its thickness.
TEST(freeform_3_floors_by_contour_and_extrude)
{
    Session s;
    std::vector<dn::ObjectId> secs;
    for (double z : {0.0, 20000.0, 40000.0}) {
        // 33E's a_fluid_04 tower: ellipses 9000 x 6000, 8000 x 7000, 6000 x 6500.
        const double a = z == 0 ? 9000 : z == 20000 ? 8000 : 6000, b = z == 0 ? 6000 : z == 20000 ? 7000 : 6500;
        ON_Ellipse e(ON_Plane(P(0, 0, z), ON_3dVector::ZAxis), a, b);
        ON_NurbsCurve nc;
        e.GetNurbForm(nc);
        secs.push_back(s.doc.add(nc));
    }
    s.doc.setSelection(secs);
    auto before = s.ids();
    s.run.typed("Loft");
    s.run.input(dn::Input::enter());
    const auto loft = s.newSince(before);
    CHECK(loft.size() == 1);
    if (loft.size() != 1) return;
    s.doc.setSelection(loft);
    s.run.typed("Cap");
    const dn::ObjectId mass = loft.front();
    const auto levels = dn::intent::floorLevels(0, 40000, 4000, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN(), 0, 300);
    CHECK(levels.size() == 9 && std::abs(levels.front() - 4000) < 1e-9 && std::abs(levels.back() - 36000) < 1e-9);
    const auto t0 = std::chrono::steady_clock::now();
    s.doc.setSelection({mass});
    before = s.ids();
    s.line("Contour 0,0,4000 0,0,4001 4000");
    auto curves = s.newSince(before);
    // The ones not at a level (z 0, z 40000 if any) are left out, as the intent deletes them.
    std::vector<dn::ObjectId> keep;
    for (dn::ObjectId id : curves) {
        const double z = s.doc.find(id)->geometry->BoundingBox().m_min.z;
        for (double l : levels)
            if (std::abs(z - l) < 1e-3) keep.push_back(id);
    }
    CHECK(keep.size() == 9);
    s.doc.setSelection(keep);
    before = s.ids();
    s.line("ExtrudeCrv Solid=Yes DeleteInput=Yes Direction 0,0,0 0,0,-1 300");
    const auto slabs = s.newSince(before);
    const double took = secondsSince(t0);
    std::printf("  floors: %zu slabs in %.2f s\n", slabs.size(), took);
    CHECK(slabs.size() == 9);
    CHECK(took < testing::loadScaled(10));
    CHECK(s.doc.find(mass) != nullptr);  // the mass is kept
    for (dn::ObjectId id : slabs) {
        const ON_Brep* b = s.brep(id);
        CHECK(b && b->IsSolid());
        if (!b) continue;
        const ON_BoundingBox bb = b->BoundingBox();
        CHECK(std::abs(bb.m_max.z - bb.m_min.z - 300) < 1e-6);
        // Area by volume / thickness against the ellipse-like section's own area (close to pi a b at that height).
        const double area = dn::meshVolume(*b) / 300;
        const double rx = 0.5 * (bb.m_max.x - bb.m_min.x), ry = 0.5 * (bb.m_max.y - bb.m_min.y);
        CHECK(std::abs(area - ON_PI * rx * ry) < 0.02 * area);
    }
}

// Acceptance 4: Panelize a double-curved surface: panels within the range, the warp reported, flat panels flat.
TEST(freeform_4_panelize_double_curved_surface)
{
    auto r = roof();
    CHECK(r && r->IsValid());
    if (!r) return;
    for (dn::PanelMode mode : {dn::PanelMode::PlanarQuad, dn::PanelMode::Quad, dn::PanelMode::Triangle}) {
        dn::PanelizeOptions o;
        o.mode = mode;
        o.minSize = 1200, o.maxSize = 1800;
        o.gap = 20;
        const auto t0 = std::chrono::steady_clock::now();
        const dn::PanelizeResult p = dn::panelize(r->m_F[0], o, 0.01);
        const double took = secondsSince(t0);
        CHECK(p.error.empty());
        std::printf("  %s: %zu panels (%d x %d), sides %.0f-%.0f, warp max %.1f mean %.1f, off surface %.1f, %d types, %.2f s%s\n",
                    dn::panelModeName(mode), p.panels.size(), p.uCount, p.vCount, p.minSide, p.maxSide, p.maxWarp, p.meanWarp,
                    p.maxOffSurface, p.types, took, p.sharedCorners ? ", shared corners" : "");
        for (const std::string& n : p.notes) std::printf("    note: %s\n", n.c_str());
        CHECK(!p.panels.empty() && p.breps.size() == p.panels.size());
        // The sides within the range (quads; triangles' diagonals are longer by design).
        if (mode != dn::PanelMode::Triangle) CHECK(p.minSide >= 1200 - 1 && p.maxSide <= 1800 + 1);
        if (mode != dn::PanelMode::Triangle) CHECK(p.maxWarp > 0);  // a double-curved surface: quads are warped
        else CHECK(p.maxWarp == 0 && p.panels[0].corners.size() == 3);
        CHECK(p.types >= 1 && p.types <= int(p.panels.size()));
        CHECK(took < testing::loadScaled(30));
        // Flat modes: every panel flat, with the joint left (its cut smaller than the cell).
        if (mode != dn::PanelMode::Quad)
            for (const auto& b : p.breps) {
                CHECK(b && b->m_F.Count() == 1 && b->m_F[0].SurfaceOf()->IsPlanar(nullptr, 0.05));
                if (!b) break;
            }
        if (mode == dn::PanelMode::PlanarQuad) {
            // Flat quads that still meet corner to corner, where that keeps them near the surface; this roof is twisted
            // a little in every cell (0.6), which shared corners would undo only by bending the grid 146 off: each
            // panel flattened on its own instead, said in a note.
            CHECK(p.sharedCorners ? p.planarizeMove <= 4 * p.maxWarp + 0.1 : !p.notes.empty());
            CHECK(p.maxOffSurface < 20);
        }
        const auto lines = dn::panelizeSummary(p, "mm");
        bool hasWarp = false, hasTypes = false;
        for (const auto& l : lines) hasWarp = hasWarp || l.rfind("warp: max", 0) == 0, hasTypes = hasTypes || l.rfind("types:", 0) == 0;
        CHECK(hasWarp && hasTypes);
    }
    // Counts given: exactly that grid; a flat surface: no warp, one type.
    dn::PanelizeOptions o;
    o.uCount = 6, o.vCount = 4;
    o.mode = dn::PanelMode::PlanarQuad;
    ON_PlaneSurface flat(ON_xy_plane);
    flat.SetExtents(0, ON_Interval(0, 6000));
    flat.SetExtents(1, ON_Interval(0, 4000));
    ON_Brep fb;
    ON_Surface* flatCopy = new ON_PlaneSurface(flat);
    fb.Create(flatCopy);
    const dn::PanelizeResult q = dn::panelize(fb.m_F[0], o, 0.01);
    CHECK(q.panels.size() == 24 && q.maxWarp < 1e-6 && q.types == 1);
    CHECK(std::abs(q.minSide - 1000) < 1e-6 && std::abs(q.maxSide - 1000) < 1e-6);
    CHECK(std::abs(q.minCut[0] - 1000) < 1e-6);  // no joint: cut as the cell
    o.gap = 20;
    const dn::PanelizeResult g = dn::panelize(fb.m_F[0], o, 0.01);
    CHECK(std::abs(g.maxCut[0] - 980) < 1e-6 && std::abs(g.maxCut[1] - 980) < 1e-6);
    // Too many panels: refused with the count.
    o.uCount = 0, o.vCount = 0, o.size = 10;
    const dn::PanelizeResult big = dn::panelize(fb.m_F[0], o, 0.01);
    CHECK(big.error.find("more than") != std::string::npos);
}

TEST(freeform_5_panelize_command_message)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*roof());
    s.doc.setSelection({id});
    const auto before = s.ids();
    s.line("Panelize Mode=PlanarQuad MinSize=1200 MaxSize=1800 Gap=20");
    CHECK(!s.run.active());
    const auto made = s.newSince(before);
    std::printf("  %s", s.said.c_str());
    CHECK(made.size() > 100);
    CHECK(s.doc.find(id) != nullptr);
    CHECK(s.said.find("PlanarQuad panels on 1 face") != std::string::npos);
    CHECK(s.said.find("warp: max") != std::string::npos && s.said.find("types:") != std::string::npos);
    // UnrollSrf of a few of them: their cut sizes.
    s.doc.setSelection({made[0], made[1], made[2]});
    s.said.clear();
    s.run.typed("UnrollSrf");
    s.run.input(dn::Input::enter());
    std::printf("  %s", s.said.c_str());
    CHECK(s.said.find("Cut sizes (the smallest rectangle round each piece): ") != std::string::npos);
}

TEST(freeform_6_cylinder_two_point_axis)
{
    Session s;
    s.line("Cylinder DirectionConstraint=None 0,0,3000 3000 20000,0,3000");
    CHECK(!s.run.active());
    const ON_Brep* b = s.doc.objects().empty() ? nullptr : ON_Brep::Cast(s.doc.objects().back().geometry.get());
    CHECK(b && b->IsSolid());
    if (!b) return;
    const ON_BoundingBox bb = b->BoundingBox();
    CHECK(std::abs(bb.m_min.x) < 1e-6 && std::abs(bb.m_max.x - 20000) < 1e-6);
    CHECK(std::abs(bb.m_min.y + 3000) < 1e-3 && std::abs(bb.m_max.y - 3000) < 1e-3);
    CHECK(std::abs(bb.m_min.z) < 1e-3 && std::abs(bb.m_max.z - 6000) < 1e-3);
    CHECK(std::abs(dn::meshVolume(*b) - ON_PI * 9e6 * 20000) < 0.002 * ON_PI * 9e6 * 20000);
    // A slanted axis, and Vertical back as before.
    s.line("Cylinder DirectionConstraint=None 0,0,0 1 3,4,0");
    const ON_Brep* c = ON_Brep::Cast(s.doc.objects().back().geometry.get());
    if (c) std::printf("  slanted: volume %g, box %g %g %g - %g %g %g\n", dn::meshVolume(*c), c->BoundingBox().m_min.x, c->BoundingBox().m_min.y, c->BoundingBox().m_min.z, c->BoundingBox().m_max.x, c->BoundingBox().m_max.y, c->BoundingBox().m_max.z);
    CHECK(c && std::abs(dn::meshVolume(*c) - ON_PI * 5) < 0.005 * ON_PI * 5);
    s.line("Cylinder 0,0,0 2 7");
    const ON_Brep* d = ON_Brep::Cast(s.doc.objects().back().geometry.get());
    CHECK(d && std::abs(d->BoundingBox().m_max.z - 7) < 1e-6);
}

TEST(freeform_7_boolean_intersection_keeps_its_input)
{
    Session s;
    s.line("Box 0,0,0 10,10,0 10");
    s.line("Box 5,5,5 15,15,0 10");
    const auto two = s.ids();
    CHECK(two.size() == 2);
    s.doc.setSelection({two[0]});
    s.line("BooleanIntersection DeleteInput=No");
    s.doc.setSelection({two[1]});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == 3);
    CHECK(s.doc.find(two[0]) && s.doc.find(two[1]));
    CHECK(s.said.find("kept") != std::string::npos);
    // Without it, as before: both used up.
    Session t;
    t.line("Box 0,0,0 10,10,0 10");
    t.line("Box 5,5,5 15,15,0 10");
    const auto ab = t.ids();
    t.doc.setSelection({ab[0]});
    t.run.typed("BooleanIntersection");
    t.doc.setSelection({ab[1]});
    t.run.input(dn::Input::enter());
    CHECK(t.doc.objects().size() == 1);
    // BooleanUnion with a ready selection and the option: runs once the option is given.
    Session u;
    u.line("Box 0,0,0 10,10,0 10");
    u.line("Box 5,5,5 15,15,0 10");
    u.doc.setSelection(u.ids());
    u.line("BooleanUnion DeleteInput=No");
    CHECK(!u.run.active() && u.doc.objects().size() == 3);
}

TEST(freeform_8_words_levels_and_rebuild_search)
{
    using dn::intent::freeformOpsForQuery;
    auto first = [](const std::string& q) {
        const auto v = freeformOpsForQuery(q);
        return v.empty() ? std::string() : v.front();
    };
    CHECK(first("loft a shell through sections") == "envelope");
    CHECK(first("cut floors from the tower") == "floors");
    CHECK(first("panelize the facade") == "panelize");
    CHECK(first("curtain wall panels") == "panelize");
    CHECK(first("unroll the strips flat") == "unroll");
    CHECK(first("blend two surfaces") == "blend");
    CHECK(first("match a surface edge G2") == "match");
    CHECK(first("rebuild lighter") == "rebuild");
    CHECK(first("fair a wiggly curve") == "fair");
    CHECK(freeformOpsForQuery("drill a hole").empty());
    CHECK(freeformOpsForQuery("cut in half").empty());
    // Levels: first and last given, a count.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    auto l = dn::intent::floorLevels(0, 40000, 4000, 4000, 20000, 0, 300);
    CHECK(l.size() == 5 && l.back() == 20000);
    l = dn::intent::floorLevels(0, 40000, 4000, nan, nan, 3, 300);
    CHECK(l.size() == 3);
    l = dn::intent::floorLevels(0, 40000, 3500, nan, nan, 0, 300);
    CHECK(l.size() == 11 && std::abs(l.back() - 38500) < 1e-9);
    // The point count search: doubling until one is within, then halving the gap.
    std::vector<int> within, over;
    auto devAt = [](int n) { return 1000.0 / (n * n); };  // within 1 from 32 points
    int n = dn::intent::nextPointCount(4, 256, within, over), tries = 0;
    while (n && tries++ < 20) {
        (devAt(n) <= 1 ? within : over).push_back(n);
        n = dn::intent::nextPointCount(4, 256, within, over);
    }
    CHECK(!within.empty() && *std::min_element(within.begin(), within.end()) == 32);
    CHECK(tries < 12);
}
