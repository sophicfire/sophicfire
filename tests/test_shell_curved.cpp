// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Shell on solids with curved faces (docs/commands/shell_curved.md, section 5).
#include <cmath>
#include <memory>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/MoveFace.h"
#include "core/ShellCurved.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

// The face whose middle lies farthest along `dir` (the top face for +z).
int faceTowards(const ON_Brep& b, const ON_3dVector& dir)
{
    int best = -1;
    double bestD = -ON_DBL_MAX;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const double d = ON_3dVector(b.m_F[f].BoundingBox().Center()) * dir;
        if (d > bestD) bestD = d, best = f;
    }
    return best;
}

std::unique_ptr<ON_Brep> cylinder()
{
    return std::unique_ptr<ON_Brep>(ON_BrepCylinder(ON_Cylinder(ON_Circle(P(0, 0), 5), 10), true, true));
}

double volume(const ON_Brep& b) { return std::abs(dn::meshVolume(b)); }
}  // namespace

TEST(shell_curved_1_2_cylinder)
{
    auto c = cylinder();
    const int top = faceTowards(*c, ON_3dVector::ZAxis);
    auto cup = dn::shellSolid(*c, {top}, 1, 0.001);
    CHECK(cup.brep && cup.brep->IsSolid() && cup.brep->IsValid());
    if (cup.brep) {
        CHECK(near(volume(*cup.brep), ON_PI * (25 * 10 - 16 * 9), 0.005));
        // Its box is the cylinder's (not the planes and grown surfaces the inside was cut from).
        const ON_BoundingBox bb = cup.brep->BoundingBox();
        CHECK(std::abs(bb.m_min.x + 5) < 1e-3 && std::abs(bb.m_max.x - 5) < 1e-3 && std::abs(bb.m_min.z) < 1e-3 &&
              std::abs(bb.m_max.z - 10) < 1e-3);
    }
    // 2: no opening: sealed hollow.
    auto hollow = dn::shellSolid(*c, {}, 1, 0.001);
    CHECK(hollow.brep && hollow.brep->IsSolid());
    if (hollow.brep) CHECK(near(volume(*hollow.brep), ON_PI * (25 * 10 - 16 * 8), 0.005));
    // 8: a curved face cannot be an opening.
    const int side = faceTowards(*c, ON_3dVector::XAxis);
    auto curved = dn::shellSolid(*c, {side}, 1, 0.001);
    CHECK(!curved.brep && curved.why.find("Openings must be flat") != std::string::npos);
}

namespace {
// A 10 box with edges rounded 2: all twelve, or (topSharp) all but the four round the top.
std::unique_ptr<ON_Brep> roundedBox(bool topSharp)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    for (const char* t : {"Box", "0,0", "10,10", "10"}) run.typed(t);
    const auto id = doc.objects().back().id;
    doc.clearSelection();
    run.typed("FilletEdge");
    run.typed("Radius");
    run.typed("2");
    const auto* box = ON_Brep::Cast(doc.find(id)->geometry.get());
    std::vector<std::pair<std::uint64_t, int>> parts;
    for (int e = 0; e < box->m_E.Count(); ++e) {
        const ON_BrepEdge& ed = box->m_E[e];
        if (topSharp && std::abs(ed.PointAtStart().z - 10) < 1e-9 && std::abs(ed.PointAtEnd().z - 10) < 1e-9) continue;
        parts.push_back({id, e});
    }
    run.input(dn::Input::pickedEdges(parts));
    run.typed("");
    run.typed("");
    const auto* r = ON_Brep::Cast(doc.objects().back().geometry.get());
    return r ? std::make_unique<ON_Brep>(*r) : nullptr;
}
}  // namespace

TEST(shell_curved_3_rounded_box)
{
    // Rounded on its four upright and four bottom edges, the top sharp, opened at the top, walls 1. Worked out from
    // rounded boxes being their core box grown by a ball: outside 744 + 61.33 pi, inside 516 + 14.67 pi.
    auto box = roundedBox(true);
    CHECK(box && box->IsSolid());
    if (!box) return;
    CHECK(near(volume(*box), 744 + 184.0 / 3 * ON_PI, 0.003));
    auto r = dn::shellSolid(*box, {faceTowards(*box, ON_3dVector::ZAxis)}, 1, 0.001);
    CHECK(r.brep && r.brep->IsSolid());
    if (r.brep) CHECK(near(volume(*r.brep), (744 + 184.0 / 3 * ON_PI) - (516 + 44.0 / 3 * ON_PI), 0.005));
    // Every edge rounded: the top face meets its neighbours smoothly, so it cannot be the opening (yet)...
    auto all = roundedBox(false);
    CHECK(all && all->m_F.Count() == 26);
    if (!all) return;
    auto open = dn::shellSolid(*all, {faceTowards(*all, ON_3dVector::ZAxis)}, 1, 0.001);
    CHECK(!open.brep && open.why.find("edges must be sharp") != std::string::npos);
    // ...but it hollows: outside 648 + 82.67 pi, inside a rounded box 8 with corners 1: 432 + 19.33 pi.
    auto sealed = dn::shellSolid(*all, {}, 1, 0.001);
    CHECK(sealed.brep && sealed.brep->IsSolid());
    if (sealed.brep) CHECK(near(volume(*sealed.brep), (648 + 248.0 / 3 * ON_PI) - (432 + 58.0 / 3 * ON_PI), 0.005));
}

TEST(shell_curved_4_5_7_sphere)
{
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0), 10)));
    auto hollow = dn::shellSolid(*ball, {}, 1, 0.001);
    CHECK(hollow.brep && hollow.brep->IsSolid());
    if (hollow.brep) CHECK(near(volume(*hollow.brep), 4.0 / 3 * ON_PI * (1000 - 729), 0.005));
    // 5: half a ball, flat face up, opened: a bowl.
    ON_3dPoint c[8] = {P(-20, -20, 0), P(20, -20, 0), P(20, 20, 0), P(-20, 20, 0),
                       P(-20, -20, 20), P(20, -20, 20), P(20, 20, 20), P(-20, 20, 20)};
    std::unique_ptr<ON_Brep> lid(ON_BrepBox(c));
    auto halves = dn::booleanSolids(*ball, *lid, dn::BooleanOp::Difference, 0.001);
    CHECK(halves.breps.size() == 1);
    if (halves.breps.size() == 1) {
        const ON_Brep& half = *halves.breps[0];
        auto bowl = dn::shellSolid(half, {faceTowards(half, ON_3dVector::ZAxis)}, 1, 0.001);
        CHECK(bowl.brep && bowl.brep->IsSolid());
        if (bowl.brep) CHECK(near(volume(*bowl.brep), 2.0 / 3 * ON_PI * (1000 - 729), 0.005));
    }
    // 7: a ball of radius 2 with walls 3: refused, saying how thick they can be.
    std::unique_ptr<ON_Brep> small(ON_BrepSphere(ON_Sphere(P(0, 0), 2)));
    auto thick = dn::shellSolid(*small, {}, 3, 0.001);
    CHECK(!thick.brep && thick.why.find("at most 2 mm") != std::string::npos);
    CHECK(near(dn::maxShellThickness(*small, {}), 2, 1e-6));
}

TEST(shell_curved_6_ellipsoid)
{
    // The markup's ellipsoid, as made and rebuilt 16 x 9 cubic: hollowed with walls 1.
    for (bool rebuilt : {false, true}) {
        dn::Document doc;
        dn::CommandRunner run{doc};
        for (const char* t : {"Ellipsoid", "-27.1204,4.9362,0", "24.7995,-5.40755,0", "30.7598,14.3919,0", "30.7598,14.3919,24.8888"})
            run.typed(t);
        const auto id = doc.objects().back().id;
        if (rebuilt) {
            doc.setSelection({id});
            for (const char* t : {"Rebuild", "VPointCount", "9", "UPointCount", "16", "UDegree", "3", "VDegree", "3", ""}) run.typed(t);
        }
        const auto* e = ON_Brep::Cast(doc.find(id)->geometry.get());
        CHECK(e && e->IsSolid());
        if (!e) continue;
        auto r = dn::shellSolid(*e, {}, 1, 0.001);
        CHECK(r.brep && r.brep->IsSolid());
        if (!r.brep) {
            std::printf("  ellipsoid (rebuilt %d): %s\n", rebuilt, r.why.c_str());
            continue;
        }
        // The wall's volume: a little under the surface's area times the thickness (the inside is smaller, as the
        // surface curves in): measured 0.966 of it for this ellipsoid, made or rebuilt alike.
        const double shell = volume(*r.brep), area = dn::meshBrep(*e).area();
        CHECK(shell > 0.94 * area && shell < 0.99 * area);
    }
}

TEST(shell_curved_10_command_undo)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto c = cylinder();
    const auto id = doc.add(*c);
    const int top = faceTowards(*c, ON_3dVector::ZAxis);
    run.typed("Shell");
    run.typed("Thickness");
    run.typed("1");
    run.input(dn::Input::pickedFace(id, top, P(0, 0, 10)));
    run.typed("");
    const auto* cup = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(!run.active() && cup && cup->IsSolid() && near(volume(*cup), ON_PI * (25 * 10 - 16 * 9), 0.005));
    run.typed("Undo");
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), ON_PI * 250, 0.005));
}

// Markups 20261111-232957 and -233205: an open box (its top taken off) and a ball trimmed flat could not be shelled
// ("needs a closed solid"); a number typed while picking faces was not taken as the thickness.
TEST(shell_open_shapes)
{
    // A 10 box without its top, walls 1: the same as opening the top of the closed box (424).
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    ON_Brep topless(*box);
    topless.DeleteFace(topless.m_F[faceTowards(topless, ON_3dVector::ZAxis)], true);
    topless.Compact();
    CHECK(!topless.IsSolid());
    auto r = dn::shellSolid(topless, {}, 1, 0.001);
    CHECK(r.brep && r.brep->IsSolid());
    if (r.brep) CHECK(near(volume(*r.brep), 424, 0.002));
    // A ball of radius 10 trimmed flat at z 5 (the cap above taken away), through the commands, walls typed as "1":
    // a bowl, 1125 pi - 849.33 pi.
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0), 10)));
    const auto b = doc.add(*ball);
    auto* ps = new ON_PlaneSurface(ON_Plane(P(0, 0, 5), ON_3dVector::ZAxis));
    ps->SetExtents(0, ON_Interval(-20, 20), true);
    ps->SetExtents(1, ON_Interval(-20, 20), true);
    ON_Brep sheet;
    ON_Surface* s = ps;
    sheet.Create(s);
    const auto cutter = doc.add(sheet);
    doc.setSelection({cutter});
    run.typed("Trim");  // the cutter selected first: straight to the part to trim away
    run.input(dn::Input::pickedFace(b, 0, P(0, 0, 10)));  // the cap is clicked: the cap goes
    run.typed("");
    const auto* bowl = ON_Brep::Cast(doc.find(b)->geometry.get());
    CHECK(bowl && !bowl->IsSolid() && bowl->m_F.Count() == 1);
    doc.setSelection({b});
    run.typed("Shell");
    run.typed("1");
    run.typed("");
    const auto* shelled = ON_Brep::Cast(doc.find(b)->geometry.get());
    CHECK(shelled && shelled->IsSolid() && said.find("Wall thickness 1.") != std::string::npos &&
          said.find("its openings stay open") != std::string::npos);
    if (shelled) CHECK(near(volume(*shelled), (1125 - 2548.0 / 3) * ON_PI, 0.005));
}

// Markup 20261111-234600: a cone narrowing upwards, its top taken off, its foot rounded: the wall moved in ended
// below the opening (it leans in) and its trimmed edge could not be grown; then the moved fillet's seam and the
// cone's new edge did not join (different parameters round one circle, a fit closing only to within tolerance).
TEST(shell_open_cone_rounded_foot)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // Profile: foot radius 10 at z 0 up to radius 6 at z 12, revolved, capped.
    ON_3dPointArray prof;
    for (const auto& p : {P(0, 0, 0), P(10, 0, 0), P(6, 0, 12), P(0, 0, 12)}) prof.Append(p);
    std::string why;
    auto cone = dn::revolveCurve(ON_PolylineCurve(prof), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, why);
    CHECK(cone && cone->IsSolid());
    if (!cone) return;
    const auto id = doc.add(*cone);
    // Round the foot (the circle at z 0 between the side and the bottom), radius 2.
    const auto* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    int foot = -1;
    for (int e = 0; e < b->m_E.Count(); ++e) {
        const ON_BrepEdge& ed = b->m_E[e];
        const ON_3dPoint m = ed.PointAt(ed.Domain().Mid());
        if (std::abs(m.z) < 1e-6 && std::abs(ON_2dVector(m.x, m.y).Length() - 10) < 1e-6) foot = e;
    }
    CHECK(foot >= 0);
    doc.clearSelection();
    run.typed("FilletEdge");
    run.typed("Radius");
    run.typed("2");
    run.input(dn::Input::pickedEdges({{id, foot}}));
    run.typed("");
    run.typed("");
    ON_Brep open(*ON_Brep::Cast(doc.objects().back().geometry.get()));
    CHECK(open.IsSolid());
    open.DeleteFace(open.m_F[faceTowards(open, ON_3dVector::ZAxis)], true);
    open.Compact();
    CHECK(!open.IsSolid());
    auto r = dn::shellSolid(open, {}, 1, 0.001);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->IsValid());
    // Rhino 8's own thickening of the same shape (inward 1) measures 830.51; this one 836.21: the difference, 5.7, is
    // the wedge between a flat rim (here) and a rim square to the leaning wall (Rhino's), worked out as 5.76.
    if (r.brep) CHECK(near(volume(*r.brep), 836.21, 0.003));
}
