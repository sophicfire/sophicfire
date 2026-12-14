// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59B (docs/commands/batch59_curved_architecture.md "59B"): flowing forms and shells. FlowLoft makes one C2 face
// from sections of different structure (a chain of lines and arcs, reversed, seams elsewhere), capped; FlowBlob keeps
// the blocks' size and does not bulge past them; FlowRibbon is one face (or a closed solid); ShellRoof comes closer to
// the compression-only form; RuledSrf says developable or not; Crumple marks bendable and folded panels; Planarize
// gives planar quads on a dome and folds where they cannot be, with the deviation; the guard finds a self-crossing and
// tight places; millimetre and metre models alike; the commands, the nodes.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FlowForms.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace dn::nodes::kindlib {
const std::vector<std::string>& flowWords();
}

using namespace dn;
namespace fl = dn::flow;

namespace {

// A rounded rectangle at height z (half sides a, b, corner radius r) turned by `turn` radians, as a chain of lines and
// arcs; starting at `startAt` (0..1 of the way round) and reversed when asked.
std::unique_ptr<ON_Curve> roundedRect(double a, double b, double r, double z, double turn, bool reversed = false, double scale = 1)
{
    a *= scale, b *= scale, r *= scale, z *= scale;
    auto pc = std::make_unique<ON_PolyCurve>();
    const ON_3dPoint c[4] = {ON_3dPoint(a - r, b - r, z), ON_3dPoint(-a + r, b - r, z), ON_3dPoint(-a + r, -b + r, z), ON_3dPoint(a - r, -b + r, z)};
    for (int k = 0; k < 4; ++k) {
        const double a0 = k * ON_PI / 2;
        ON_Arc arc(ON_Circle(ON_Plane(c[k], ON_3dVector::ZAxis), r), ON_Interval(a0, a0 + ON_PI / 2));
        if (pc->Count()) pc->Append(new ON_LineCurve(pc->PointAtEnd(), arc.StartPoint()));
        pc->Append(new ON_ArcCurve(arc));
    }
    pc->Append(new ON_LineCurve(pc->PointAtEnd(), pc->PointAtStart()));
    ON_Xform rot;
    rot.Rotation(turn, ON_3dVector::ZAxis, ON_3dPoint(0, 0, z));
    pc->Transform(rot);
    if (reversed) pc->Reverse();
    return pc;
}

std::unique_ptr<ON_Curve> ellipse(double a, double b, double z, double scale = 1)
{
    ON_Ellipse e(ON_Plane(ON_3dPoint(0, 0, z * scale), ON_3dVector::ZAxis), a * scale, b * scale);
    auto nc = std::make_unique<ON_NurbsCurve>();
    e.GetNurbForm(*nc);
    return nc;
}

// An interpolating curve through points (scaled).
std::unique_ptr<ON_Curve> through(const std::vector<ON_3dPoint>& pts, double scale = 1)
{
    std::vector<ON_3dPoint> p;
    std::vector<double> t;
    for (size_t i = 0; i < pts.size(); ++i) p.push_back(pts[i] * scale), t.push_back(double(i) / double(pts.size() - 1));
    return fl::interpolateCubic(p, t);
}

std::unique_ptr<ON_Brep> brepOf(ON_Surface* s)
{
    auto b = std::make_unique<ON_Brep>();
    b->Create(s);
    return b;
}

std::unique_ptr<ON_Brep> dome(double R, double scale = 1)
{
    R *= scale;
    ON_Arc arc(ON_Circle(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis), R), ON_Interval(0.15, ON_PI / 2));
    auto* rev = new ON_RevSurface();
    rev->m_curve = new ON_ArcCurve(arc);
    rev->m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    ON_NurbsSurface* ns = rev->NurbsSurface();
    delete rev;
    return brepOf(ns);
}

// A synclastic cap that is not a surface of revolution: a cubic patch over a rectangle, raised in the middle and twisted.
std::unique_ptr<ON_Brep> twistedCap(double L, double h, double scale = 1)
{
    L *= scale, h *= scale;
    auto* s = new ON_NurbsSurface(3, false, 4, 4, 5, 5);
    for (int d = 0; d < 2; ++d) ON_MakeClampedUniformKnotVector(4, 5, s->m_knot[d], 1.0);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) {
            const double x = L * (i - 2) / 2, y = 0.7 * L * (j - 2) / 2;
            const double z = h * (1 - 0.25 * (i - 2) * (i - 2)) * (1 - 0.25 * (j - 2) * (j - 2)) + 0.12 * h * (i - 2) * (j - 2);
            s->SetCV(i, j, ON_3dPoint(x + 0.1 * L * (j - 2) / 2, y, z));
        }
    return brepOf(s);
}

}  // namespace

TEST(flow_59b_fit_closed_and_open)
{
    // A circle fitted with 12 periodic points stays within 0.1 % of its radius.
    ON_Circle c(ON_Plane::World_xy, 10);
    ON_ArcCurve arc(c);
    std::vector<ON_3dPoint> pts = fl::evenPoints(arc, 160, true);
    std::vector<double> t;
    for (size_t i = 0; i < pts.size(); ++i) t.push_back(double(i) / pts.size());
    auto f = fl::fitUniformCubic(pts, t, 12, true);
    CHECK(f && f->IsPeriodic());
    if (f) CHECK(fl::maxDistance(*f, pts) < 0.01);
    // Interpolation through points: passes through them.
    auto ic = fl::interpolateCubic({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 2, 0), ON_3dPoint(3, 2, 1), ON_3dPoint(4, 0, 0)}, {0, 0.3, 0.7, 1});
    CHECK(ic != nullptr);
    if (ic) CHECK(ic->PointAt(0.3).DistanceTo(ON_3dPoint(1, 2, 0)) < 1e-9 && ic->PointAt(0.7).DistanceTo(ON_3dPoint(3, 2, 1)) < 1e-9);
}

TEST(flow_59b_loft_one_face_g2_capped)
{
    for (double scale : {1.0, 1000.0}) {
        // Sections of different structure: a chain of lines and arcs (reversed), an ellipse, a turned rounded rectangle.
        auto a = roundedRect(20, 12, 4, 0, 0, true, scale);
        auto b = ellipse(16, 11, 12, scale);
        auto c = roundedRect(14, 9, 5, 24, 0.5, false, scale);
        auto d = ellipse(8, 6, 34, scale);
        // Given out of order: d, a, c, b.
        fl::FlowLoftOptions o;
        const auto r = fl::flowLoft({d.get(), a.get(), c.get(), b.get()}, o, 0.001 * scale);
        std::printf("  scale %g: %s; %d points, deviation %.4g, capped %d, reordered %d reversed %d\n", scale, r.error.c_str(), r.points, r.deviation, r.capped,
                    r.reordered, r.reversed);
        CHECK(r.brep != nullptr);
        if (!r.brep) continue;
        std::printf("  quality: %s\n", r.quality.text().c_str());
        CHECK(r.capped && r.brep->IsSolid());
        CHECK(r.brep->m_F.Count() == 3);  // the side and two caps
        CHECK(r.reordered && r.reversed);
        CHECK(r.quality.faces == 1 && r.quality.continuity == 2 && !r.quality.selfIntersects && r.quality.ok());
        CHECK(r.deviation <= 0.002 * 50 * scale);
        CHECK(r.points <= 48);
        // The side is one surface of one structure: a cubic, its points the same each way.
        const ON_Surface* side = r.brep->m_F[0].SurfaceOf();
        ON_NurbsSurface ns;
        CHECK(side && side->GetNurbForm(ns) && ns.Degree(0) == 3 && ns.Degree(1) == 3);
    }
}

TEST(flow_59b_loft_open_sections)
{
    // Three open roof sections (arches of different spans) along x: one smooth face, no caps.
    auto a = through({ON_3dPoint(0, -10, 0), ON_3dPoint(0, 0, 6), ON_3dPoint(0, 10, 0)});
    auto b = through({ON_3dPoint(15, 12, 0), ON_3dPoint(15, 0, 9), ON_3dPoint(15, -12, 0)});  // the other way round
    auto c = through({ON_3dPoint(30, -8, 0), ON_3dPoint(30, -2, 5), ON_3dPoint(30, 8, 0)});
    const auto r = fl::flowLoft({a.get(), b.get(), c.get()}, {}, 0.001);
    CHECK(r.brep && r.brep->m_F.Count() == 1 && !r.capped && r.reversed);
    CHECK(r.quality.ok());
}

TEST(flow_59b_blob_keeps_size_no_bulge)
{
    for (double scale : {1.0, 1000.0}) {
        // One block: the smooth surface reaches the block's size (subd_from_blocks' cage alone was ~84 %).
        std::vector<Block> one(1);
        one[0].box = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(40 * scale, 20 * scale, 12 * scale));
        const auto r1 = fl::flowBlob(one, {}, 0.001 * scale);
        CHECK(r1.subd != nullptr);
        std::printf("  one block (scale %g): shrink %.3f -> %.3f, bulge %.4g -> %.4g, share %.3f %.3f %.3f\n", scale, r1.shrinkBefore, r1.shrinkAfter, r1.bulgeBefore,
                    r1.bulgeAfter, r1.sizeShare[0], r1.sizeShare[1], r1.sizeShare[2]);
        CHECK(r1.shrinkAfter < 0.03 && r1.bulgeAfter < 0.005 * 46 * scale);
        // One segment: subd_from_blocks' cage shrinks to ~84 %; FitSize takes two segments and keeps the size.
        fl::BlobOptions one1;
        one1.segments = 1;
        one1.fitSize = false;
        const auto plain = fl::flowBlob(one, one1, 0.001 * scale);
        one1.fitSize = true;
        const auto r1b = fl::flowBlob(one, one1, 0.001 * scale);
        std::printf("  one block, segments 1: plain shrink %.3f; fitted (segments %d) %.3f\n", plain.shrinkAfter, r1b.segments, r1b.shrinkAfter);
        CHECK(plain.subd && plain.shrinkAfter > 0.1 && r1b.subd && r1b.segments == 2 && r1b.shrinkAfter < 0.03);
        // An L of two blocks and a tower: no bulge past the concave corners (within 1 % of the size).
        std::vector<Block> L(3);
        L[0].box = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(40 * scale, 14 * scale, 10 * scale));
        L[1].box = ON_BoundingBox(ON_3dPoint(26 * scale, 0, 0), ON_3dPoint(40 * scale, 36 * scale, 10 * scale));
        L[2].box = ON_BoundingBox(ON_3dPoint(28 * scale, 22 * scale, 0), ON_3dPoint(38 * scale, 34 * scale, 26 * scale));
        const auto r2 = fl::flowBlob(L, {}, 0.001 * scale);
        CHECK(r2.subd != nullptr);
        const double size = 60 * scale;
        std::printf("  L + tower: shrink %.3f -> %.3f, bulge %.4g -> %.4g (%.2f %% of the size), %s\n", r2.shrinkBefore, r2.shrinkAfter, r2.bulgeBefore, r2.bulgeAfter,
                    100 * r2.bulgeAfter / size, r2.quality.text().c_str());
        CHECK(r2.shrinkAfter < 0.05);
        CHECK(r2.bulgeAfter < 0.01 * size);
        CHECK(!r2.quality.selfIntersects);
    }
}

TEST(flow_59b_ribbon_surface_and_solid)
{
    for (double scale : {1.0, 1000.0}) {
        // Ground - wall - roof - down again: a centre curve in the xz plane.
        auto c = through({ON_3dPoint(0, 0, 0), ON_3dPoint(12, 0, 0.2), ON_3dPoint(20, 0, 4), ON_3dPoint(22, 0, 9), ON_3dPoint(30, 0, 12), ON_3dPoint(42, 0, 10),
                          ON_3dPoint(50, 0, 4), ON_3dPoint(56, 0, 0)},
                         scale);
        fl::RibbonOptions o;
        o.width = 10 * scale;
        o.endWidth = 16 * scale;
        const auto r = fl::flowRibbon(*c, o, 0.001 * scale);
        CHECK(r.brep && r.brep->m_F.Count() == 1);
        std::printf("  ribbon (scale %g): %d points, deviation %.3g, %s\n", scale, r.points, r.deviation, r.quality.text().c_str());
        CHECK(r.quality.ok());
        o.thickness = 0.4 * scale;
        o.twist = 30;
        const auto s = fl::flowRibbon(*c, o, 0.001 * scale);
        CHECK(s.brep && s.brep->IsSolid() && s.brep->m_F.Count() == 6);
        CHECK(!s.quality.selfIntersects);
    }
}

TEST(flow_59b_shell_roof_nudged)
{
    for (double scale : {1.0, 1000.0}) {
        fl::ShellRoofOptions o;
        o.height = 8 * scale;
        o.metersPerUnit = scale > 1 ? 0.001 : 1;
        o.nudge = 0.6;
        const std::vector<ON_3dPoint> four = {ON_3dPoint(0, 0, 0), ON_3dPoint(30 * scale, 0, 0), ON_3dPoint(30 * scale, 26 * scale, 0), ON_3dPoint(0, 26 * scale, 0)};
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = fl::shellRoof(four, o, 0.001 * scale);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.brep != nullptr);
        std::printf("  four supports (scale %g): p90 %.3f -> %.3f, max %.3f -> %.3f (%s -> %s), %.0f ms; %s\n", scale, r.p90Before, r.p90After, r.maxBefore, r.maxAfter,
                    r.readingBefore.c_str(), r.readingAfter.c_str(), ms, r.quality.text().c_str());
        CHECK(r.p90After >= 0 && r.p90After < r.p90Before);
        CHECK(r.quality.faces == 1 && !r.quality.selfIntersects);
        // The top at the height.
        if (r.surface) CHECK(std::fabs(r.surface->BoundingBox().m_max.z - 8 * scale) < 1.5 * scale);
    }
    // Three and five supports work too; a thickness gives a solid.
    fl::ShellRoofOptions o;
    o.height = 6;
    o.metersPerUnit = 1;
    o.thickness = 0.12;
    const auto five = fl::shellRoof({ON_3dPoint(0, 0, 0), ON_3dPoint(20, -4, 0), ON_3dPoint(30, 12, 0), ON_3dPoint(14, 26, 0), ON_3dPoint(-6, 16, 0)}, o, 0.001);
    CHECK(five.brep && five.brep->IsSolid());
    // Three supports: a surface (the corner added on the third side is tight: see 59B's notes).
    o.thickness = 0;
    const auto three = fl::shellRoof({ON_3dPoint(0, 0, 0), ON_3dPoint(24, 0, 0), ON_3dPoint(10, 20, 0)}, o, 0.001);
    CHECK(three.brep && three.quality.ok());
    std::printf("  three: %s\n  five: %s\n", three.quality.text().c_str(), five.quality.text().c_str());
}

TEST(flow_59b_ruled_developable_or_not)
{
    // Two parallel lines: a plane (developable); two skew lines: a twisted sheet (not).
    ON_LineCurve a(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), b(ON_3dPoint(0, 5, 0), ON_3dPoint(10, 5, 0)), c(ON_3dPoint(10, 5, 3), ON_3dPoint(0, 5, 0));
    const auto r1 = fl::ruledSurface(a, b, 0.001);
    CHECK(r1.brep && r1.developable && !r1.reversed);
    const auto r2 = fl::ruledSurface(a, c, 0.001);
    CHECK(r2.brep && !r2.developable && r2.reversed && r2.twistDeg > 5);
    // A cone between two circles of different sizes (seam moved, reversed): developable.
    ON_Circle c1(ON_Plane::World_xy, 10), c2(ON_Plane(ON_3dPoint(0, 0, 8), ON_3dVector::ZAxis), 5);
    ON_ArcCurve k1(c1), k2(c2);
    k2.ChangeClosedCurveSeam(2.0);
    k2.Reverse();
    const auto r3 = fl::ruledSurface(k1, k2, 0.001);
    CHECK(r3.brep && r3.developable && r3.reversed && r3.seamMoved);
}

TEST(flow_59b_crumple_bendable_and_folds)
{
    auto form = twistedCap(30, 10);
    fl::CrumpleOptions o;
    o.size = 3;
    o.amount = 0;
    const auto flat = fl::crumple(*form, o, 0.001);
    std::printf("  uncrumpled: %d flat, %d bendable, %d folded\n", flat.flat, flat.bendable, flat.fold);
    CHECK(flat.error.empty() && flat.panels.size() > 50);
    o.amount = 0.8;
    const auto r = fl::crumple(*form, o, 0.001);
    std::printf("  crumple: %zu panels: %d flat, %d bendable, %d folded; warp up to %.3f, folds up to %.1f deg, offset %.3g\n", r.panels.size(), r.flat, r.bendable, r.fold,
                r.maxWarp, r.maxFold, r.maxOffset);
    CHECK(r.fold > flat.fold && r.bendable > 0);
    CHECK(int(r.panels.size()) == r.flat + r.bendable + r.fold);
    for (const auto& p : r.panels) {
        if (p.kind == fl::PanelKind::Fold) CHECK(p.brep->m_F.Count() == 2);
        if (p.kind == fl::PanelKind::Bendable) CHECK(p.warp <= o.bendLimit);
    }
    // The same seed, the same skin.
    const auto again = fl::crumple(*form, o, 0.001);
    CHECK(again.fold == r.fold && again.bendable == r.bendable);
}

TEST(flow_59b_planarize_dome_and_cap)
{
    for (double scale : {1.0, 1000.0}) {
        // A dome (meridians and parallels: planar quads exist): nearly all quads flat.
        auto d = dome(20, scale);
        fl::PlanarizeOptions o;
        o.size = 3 * scale;
        const auto r = fl::planarize(*d, o, 0.001 * scale);
        std::printf("  dome (scale %g): %d quads, %d folded, %d triangles; deviation max %.4g mean %.4g\n", scale, r.quads, r.folded, r.triangles, r.maxDeviation,
                    r.meanDeviation);
        CHECK(r.error.empty());
        CHECK(r.quads > 5 * (r.folded + 1));
        CHECK(r.maxDeviation < 0.1 * o.size);
    }
    // A twisted cap: quads where they can be flat, folds elsewhere; all triangles in Triangle mode.
    auto cap = twistedCap(30, 8);
    fl::PlanarizeOptions o;
    o.size = 3;
    const auto a = fl::planarize(*cap, o, 0.001);
    std::printf("  twisted cap: %d quads, %d folded; max deviation %.4g\n", a.quads, a.folded, a.maxDeviation);
    CHECK(a.quads + a.folded > 50);
    o.mode = fl::PlanarMode::Triangle;
    const auto t = fl::planarize(*cap, o, 0.001);
    CHECK(t.quads == 0 && t.triangles > 100);
    o.mode = fl::PlanarMode::Quad;
    const auto q = fl::planarize(*cap, o, 0.001);
    CHECK(q.folded == 0 && q.quads > 50);
}

TEST(flow_59b_guard_finds_crossing_and_tight)
{
    // A figure-of-eight section lofted: the side crosses itself.
    std::vector<ON_3dPoint> eight;
    for (int i = 0; i < 40; ++i) {
        const double t = 2 * ON_PI * i / 40 + 0.37;  // the crossing off the samples
        eight.push_back(ON_3dPoint(10 * std::sin(t), 6 * std::sin(t) * std::cos(t), 0));
    }
    eight.push_back(eight.front());
    ON_PolylineCurve pl(ON_3dPointArray(eight.size()));
    ON_3dPointArray arr;
    for (const auto& p : eight) arr.Append(p);
    ON_PolylineCurve e1(arr);
    ON_PolylineCurve e2(arr);
    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 10);
    e2.Transform(up);
    const auto r = fl::flowLoft({&e1, &e2}, {}, 0.001);
    CHECK(r.brep != nullptr);
    CHECK(r.quality.selfIntersects && !r.quality.ok());
    // A tight bend marked: a tube of radius 1 checked with a limit of 2.
    ON_Circle c(ON_Plane::World_xy, 1);
    ON_ArcCurve ac(c);
    ON_Xform up2 = ON_Xform::TranslationTransformation(0, 0, 10);
    ON_ArcCurve ac2(c);
    ac2.Transform(up2);
    fl::FlowLoftOptions sixteen;
    sixteen.points = 16;
    const auto t = fl::flowLoft({&ac, &ac2}, sixteen, 0.001);
    CHECK(t.brep != nullptr);
    if (t.brep) {
        fl::QualityOptions q;
        q.minRadius = 2;
        const fl::Quality g = fl::checkQuality(*t.brep, q, 0.001);
        std::printf("  tube: %s\n", g.text().c_str());
        CHECK(!g.sharp.empty() && std::fabs(g.minRadius - 1) < 0.08);
    }
}

TEST(flow_59b_commands)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    CommandRunner runner(doc);
    std::string all;
    runner.onMessage([&](const std::string& m) { all += m + "\n"; });
    auto count = [&](const char* part) {
        int n = 0;
        for (const Object& o : doc.objects())
            if (o.layer >= 0 && doc.layers()[size_t(o.layer)].name.find(part) != std::string::npos) ++n;
        return n;
    };
    // FlowLoft on three sections, typed options before Enter.
    auto a = ellipse(16, 10, 0), b = ellipse(12, 9, 10), c = roundedRect(9, 6, 3, 18, 0.3);
    const ObjectId ia = doc.add(*a), ib = doc.add(*b), ic = doc.add(*c);
    doc.setSelection({ia, ib, ic});
    const size_t before = doc.objects().size();
    runner.typed("FlowLoft");
    runner.typed("Cap=No");
    runner.input(Input::enter());
    CHECK(!runner.active() && doc.objects().size() == before + 1);
    CHECK(all.find("FlowLoft: 3 sections rebuilt to one structure") != std::string::npos && all.find("Check: 1 face, G2") != std::string::npos);
    bool tagged = false;
    for (const Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings) tagged = tagged || (k == "flow.continuity" && v == "G2");
    CHECK(tagged);
    // The guard: a figure-of-eight refused (where it crosses said), nothing added.
    ON_3dPointArray arr;
    for (int i = 0; i <= 40; ++i) {
        const double t = 2 * ON_PI * (i % 40) / 40 + 0.37;
        arr.Append(ON_3dPoint(10 * std::sin(t), 6 * std::sin(t) * std::cos(t), 0));
    }
    ON_PolylineCurve e1(arr), e2(arr);
    e2.Transform(ON_Xform::TranslationTransformation(0, 0, 10));
    const ObjectId x1 = doc.add(e1), x2 = doc.add(e2);
    doc.setSelection({x1, x2});
    const size_t n0 = doc.objects().size();
    all.clear();
    runner.typed("FlowLoft");
    runner.input(Input::enter());
    CHECK(!runner.active() && all.find("not handed over") != std::string::npos && all.find("crosses itself") != std::string::npos);
    CHECK(doc.objects().size() == n0);
    // RuledSrf runs at once on two curves.
    ON_LineCurve l1(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), l2(ON_3dPoint(10, 6, 4), ON_3dPoint(0, 6, 0));
    doc.setSelection({doc.add(l1), doc.add(l2)});
    all.clear();
    runner.typed("RuledSrf");
    CHECK(!runner.active() && all.find("not developable") != std::string::npos && all.find("turned round") != std::string::npos);
    // ShellRoof on typed points.
    all.clear();
    doc.clearSelection();
    runner.typed("ShellRoof");
    runner.typed("Height=6");
    for (const char* p : {"0,0,0", "24,0,0", "24,20,0", "0,20,0"}) runner.typed(p);
    runner.input(Input::enter());
    CHECK(!runner.active() && all.find("ShellRoof: a shell on 4 supports") != std::string::npos && all.find("Concept only") != std::string::npos);
    // Crumple and Planarize on a curved surface: panels on their layers.
    auto cap = twistedCap(24, 6);
    const ObjectId cid = doc.add(*cap);
    doc.setSelection({cid});
    all.clear();
    runner.typed("Crumple");
    runner.typed("Amount=80");
    runner.typed("Size=3");
    runner.input(Input::enter());
    CHECK(!runner.active() && count("Bendable") > 0 && count("Fold") > 0);
    doc.setSelection({cid});
    runner.typed("Planarize");
    runner.typed("Mode=Triangle");
    runner.input(Input::enter());
    CHECK(!runner.active() && count("Triangles") > 0 && all.find("Largest deviation from the surface") != std::string::npos);
    // FlowBlob from two boxes; FlowCheck on the result.
    auto boxOf = [&](ON_3dPoint lo, ON_3dPoint hi) {
        ON_3dPoint c8[8] = {ON_3dPoint(lo.x, lo.y, lo.z), ON_3dPoint(hi.x, lo.y, lo.z), ON_3dPoint(hi.x, hi.y, lo.z), ON_3dPoint(lo.x, hi.y, lo.z),
                            ON_3dPoint(lo.x, lo.y, hi.z), ON_3dPoint(hi.x, lo.y, hi.z), ON_3dPoint(hi.x, hi.y, hi.z), ON_3dPoint(lo.x, hi.y, hi.z)};
        std::unique_ptr<ON_Brep> bx(ON_BrepBox(c8));
        return doc.add(*bx);
    };
    doc.setSelection({boxOf(ON_3dPoint(0, 0, 0), ON_3dPoint(40, 14, 10)), boxOf(ON_3dPoint(26, 0, 0), ON_3dPoint(40, 36, 10))});
    all.clear();
    runner.typed("FlowBlob");
    runner.input(Input::enter());
    CHECK(!runner.active() && all.find("FlowBlob: 2 blocks") != std::string::npos);
    CHECK(!doc.selected().empty() && ON_SubD::Cast(doc.find(doc.selected().front())->geometry.get()) != nullptr);
    all.clear();
    runner.typed("FlowCheck");
    runner.input(Input::enter());
    CHECK(all.find("FlowCheck: Object") != std::string::npos && all.find("extraordinary") != std::string::npos);
}

TEST(flow_59b_nodes)
{
    using namespace dn::nodes;
    const auto& w = kindlib::flowWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int found = 0;
    for (const NodeKind& k : nodeKinds()) {
        if (k.key.rfind("flow.", 0) != 0) continue;
        ++found;
        bool ok = has(k.name) && has(k.category) && !kindDescription(k.key).empty();
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
    }
    CHECK(found == 8);
}

// A museum of four blocks (a low wing on the side): the guard passes (the fit backs off where it would fold), the
// shell roof thickened stays light (its own grid, not a fine offset fit).
TEST(flow_59b_museum_and_light_shell)
{
    fl::ShellRoofOptions o;
    o.height = 9000;
    o.nudge = 0.6;
    o.thickness = 160;
    o.metersPerUnit = 0.001;
    const auto r = fl::shellRoof({ON_3dPoint(0, 0, 0), ON_3dPoint(32000, 0, 0), ON_3dPoint(34000, 28000, 0), ON_3dPoint(-2000, 26000, 0)}, o, 0.001);
    if (r.brep)
        for (int f = 0; f < r.brep->m_F.Count(); ++f) {
            ON_NurbsSurface ns;
            r.brep->m_F[f].SurfaceOf()->GetNurbForm(ns);
            std::printf("  shell face %d: %d x %d cvs\n", f, ns.CVCount(0), ns.CVCount(1));
            CHECK(ns.CVCount(0) * ns.CVCount(1) <= 40 * 40);
        }
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == 6);
    std::vector<Block> B(4);
    B[0].box = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(42000, 16000, 11000));
    B[1].box = ON_BoundingBox(ON_3dPoint(28000, 0, 0), ON_3dPoint(42000, 38000, 11000));
    B[2].box = ON_BoundingBox(ON_3dPoint(30000, 24000, 0), ON_3dPoint(40000, 36000, 24000));
    B[3].box = ON_BoundingBox(ON_3dPoint(-6000, 3000, 0), ON_3dPoint(8000, 13000, 6000));
    const auto b = fl::flowBlob(B, {}, 0.001);
    std::printf("  museum: %s; shrink %.3f bulge %.4g, fit kept %.2f\n", b.quality.text().c_str(), b.shrinkAfter, b.bulgeAfter, b.fitShare);
    CHECK(b.subd && b.quality.ok() && b.shrinkAfter < 0.05);
    fl::BlobOptions plain;
    plain.fitSize = false;
    const auto p = fl::flowBlob(B, plain, 0.001);
    std::printf("  museum plain: %s; shrink %.3f bulge %.4g\n", p.quality.text().c_str(), p.shrinkAfter, p.bulgeAfter);
}
