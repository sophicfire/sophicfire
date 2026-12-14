// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FoldFace (docs/commands/fold_face.md, section 5).
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FoldFace.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box(double h = 10)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, h), P(10, 0, h), P(10, 10, h), P(0, 10, h)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
int top(const ON_Brep& b)
{
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (b.m_F[f].BoundingBox().m_min.z > b.BoundingBox().m_max.z - 1e-6) return f;
    return -1;
}
// The face whose corners all lie at height z (a face's box is its untrimmed surface's, larger than the face).
int topByCorners(const ON_Brep& b, double z)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_BrepLoop* loop = b.m_F[f].OuterLoop();
        bool all = loop && loop->TrimCount() > 2;
        for (int t = 0; all && t < loop->TrimCount(); ++t) {
            const int vi = loop->Trim(t)->m_vi[0];
            all = vi >= 0 && std::abs(b.m_V[vi].point.z - z) < 1e-6;
        }
        if (all) return f;
    }
    return -1;
}
bool allFlat(const ON_Brep& b)
{
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (!b.m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) return false;
    return true;
}
bool hasCorner(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int v = 0; v < b.m_V.Count(); ++v)
        if (b.m_V[v].point.DistanceTo(p) < 1e-6) return true;
    return false;
}
}  // namespace

TEST(fold_face_out_in_both)
{
    auto b = box();
    const int t = top(*b);
    CHECK(t >= 0);
    const ON_3dPoint a = P(5, 0, 10), z = P(5, 10, 10), side = P(8, 5, 10);
    // 1: x > 5 folded 30 degrees out (a ridge along the line): its far edge sinks 2.5 and comes in to 5 + 5 cos 30.
    auto out = dn::foldFace(*b, t, a, z, side, 30, false, tol);
    const double x = 5 + 5 * std::cos(ON_PI / 6);
    CHECK(out.brep && out.brep->IsSolid() && allFlat(*out.brep));
    if (out.brep) {
        CHECK(hasCorner(*out.brep, P(x, 0, 7.5)) && hasCorner(*out.brep, P(x, 10, 7.5)));
        CHECK(near(dn::meshVolume(*out.brep), 10 * 90.40064));  // the section (0,0) (10,0) (x,7.5) (5,10) (0,10), 10 deep
    }
    // 2: both sides, 15 degrees each: a symmetric ridge (a gable).
    auto both = dn::foldFace(*b, t, a, z, side, 30, true, tol);
    const double r = 5 * std::cos(ON_PI / 12), h = 10 - 5 * std::sin(ON_PI / 12);
    CHECK(both.brep && both.brep->IsSolid() && allFlat(*both.brep));
    if (both.brep) CHECK(hasCorner(*both.brep, P(5 + r, 0, h)) && hasCorner(*both.brep, P(5 - r, 0, h)));
    // 3: in by 30 (a valley): the far edge rises 2.5.
    auto in = dn::foldFace(*b, t, a, z, side, -30, false, tol);
    CHECK(in.brep && in.brep->IsSolid() && near(dn::meshVolume(*in.brep), 10 * 102.90064) && hasCorner(*in.brep, P(x, 0, 12.5)));
}

TEST(fold_face_refused)
{
    auto b = box();
    const int t = top(*b);
    // 4: a fold line off the face.
    auto off = dn::foldFace(*b, t, P(20, 0, 10), P(20, 10, 10), P(25, 5, 10), 30, false, tol);
    CHECK(!off.brep && !off.why.empty());
    // 5: a flat box (2 high) folded out 60 degrees: the far edge sinks through the bottom, the end face would turn over.
    auto flat = box(2);
    auto over = dn::foldFace(*flat, top(*flat), P(5, 0, 2), P(5, 10, 2), P(8, 5, 2), 60, false, tol);
    CHECK(!over.brep && !over.why.empty());
    // 6: a cylinder's top.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    auto cy = dn::foldFace(*c, top(*c), P(0, -5, 10), P(0, 5, 10), P(2, 0, 10), 30, false, tol);
    CHECK(!cy.brep && !cy.why.empty());
}

TEST(fold_face_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box());
    const int t = top(*ON_Brep::Cast(doc.find(id)->geometry.get()));
    run.typed("FoldFace");
    CHECK(run.active() && run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(id, t, P(5, 5, 10)));
    CHECK(run.prompt().hoverFace.has_value());
    CHECK(run.preview(P(5, 5, 10)).curves.size() == 4 && run.preview(P(5, 5, 10)).highlight);  // the face picked: its four edges
    run.input(dn::Input::pickedFace(id, t, P(5, 0, 10)));
    run.input(dn::Input::pickedFace(id, t, P(5, 10, 10)));
    run.input(dn::Input::pickedFace(id, t, P(8, 5, 10)));
    run.typed("BothSides");
    CHECK(run.prompt().options[0].value == "Yes");
    CHECK(!run.preview(P(8, 5, 8)).curves.empty());
    run.typed("30");
    CHECK(!run.active());
    const ON_Brep* r = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(r && r->IsSolid() && r->m_F.Count() == 7);
    // 7: one undo.
    run.typed("Undo");
    CHECK(ON_Brep::Cast(doc.find(id)->geometry.get())->m_F.Count() == 6);
}

TEST(fold_face_points_off_the_plane)
{
    // In the Top view a snap can land on the bottom edge under the top one: the fold line is pressed onto the face.
    auto b = box();
    auto r = dn::foldFace(*b, top(*b), P(5, 0, 0), P(5, 10, 0), P(8, 5, 0), 30, false, tol);
    CHECK(r.brep && r.brep->IsSolid() && hasCorner(*r.brep, P(5 + 5 * std::cos(ON_PI / 6), 0, 7.5)));
}

// A fold line drawn slanted across the face, edge to edge: its ends split the two side faces' top edges, giving them a
// fifth corner that cannot stay in their plane once the part turns. Each such side face is now split along a straight
// line into the flat part that stayed and a part through the corners that moved (the user, 2026-12-03: "这个没法用啊").
TEST(fold_face_slanted_line)
{
    auto b = box();
    const int t = top(*b);
    struct Case { ON_3dPoint a, z, side; double deg; bool both; };
    const Case cases[] = {
        {P(2.5, 0, 10), P(7.5, 10, 10), P(9, 1, 10), 30, false},   // across, slanted: front and back faces split
        {P(2.5, 0, 10), P(7.5, 10, 10), P(9, 1, 10), -30, false},  // the same, a valley
        {P(2.5, 0, 10), P(7.5, 10, 10), P(9, 1, 10), 40, true},    // both sides
        {P(0, 3, 10), P(6, 0, 10), P(1, 1, 10), 25, false},        // a corner cut off, the edges at different places
        {P(4, 0, 10), P(10, 7, 10), P(9, 1, 10), 20, false},       // front edge to right edge
    };
    for (const Case& c : cases) {
        auto r = dn::foldFace(*b, t, c.a, c.z, c.side, c.deg, c.both, tol);
        CHECK(r.brep && r.brep->IsSolid());
        if (!r.brep) {
            std::printf("    refused: %s\n", r.why.c_str());
            continue;
        }
        CHECK(dn::meshVolume(*r.brep) > 0);
        CHECK(hasCorner(*r.brep, c.a) && hasCorner(*r.brep, c.z));  // the fold line's ends stay
        CHECK(allFlat(*r.brep));  // every side face split into flat parts, none twisted
        // Out takes volume away, in adds it.
        const double v = dn::meshVolume(*r.brep);
        CHECK(c.deg > 0 ? v < 1000 - 1 : v > 1000 + 1);
    }
    // Folded again on the result (its faces include the new split pieces).
    auto once = dn::foldFace(*b, t, P(2.5, 0, 10), P(7.5, 10, 10), P(9, 1, 10), 20, false, tol);
    CHECK(once.brep != nullptr);
    if (once.brep) {
        auto twice = dn::foldFace(*once.brep, topByCorners(*once.brep, 10), P(0, 2, 10), P(1.5, 10, 10), P(0.2, 9, 10), 15, false, tol);
        CHECK(twice.brep && twice.brep->IsSolid());
        if (!twice.brep) std::printf("    second fold refused: %s\n", twice.why.c_str());
    }
}

// The user, 2026-12-03 ("FoldFace能不能也加个操作轴"): at the angle, an arrow stands on the side that folds, square to the
// face; dragged down 5 at 5 from the fold line, the side turns down 45 degrees (out: a ridge), released, it is folded.
TEST(fold_face_arrow_drag)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box());
    const int t = top(*ON_Brep::Cast(doc.find(id)->geometry.get()));
    run.typed("FoldFace");
    run.input(dn::Input::pickedFace(id, t, P(5, 5, 10)));
    run.input(dn::Input::pickedFace(id, t, P(5, 0, 10)));
    run.input(dn::Input::pickedFace(id, t, P(5, 10, 10)));
    run.input(dn::Input::pickedFace(id, t, P(10, 5, 10)));  // the side: 5 from the line
    CHECK(run.active() && run.prompt().dragHandle.has_value());
    if (!run.prompt().dragHandle) return;
    CHECK(run.prompt().dragHandle->dir.z > 0.99 && run.prompt().dragHandle->base.DistanceTo(P(10, 5, 10)) < 1e-9);
    CHECK(run.preview(ON_3dPoint::UnsetPoint).handle.has_value());
    // A ray looking along -x through the arrow's line at height z.
    auto drag = [&](double z, int part) {
        run.setCursorRay(ON_Line(P(30, 5, z), P(-30, 5, z)), {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        run.input(in);
    };
    drag(11, 0);
    drag(8, 1);
    CHECK(run.active() && run.preview(ON_3dPoint::UnsetPoint).readout.find("30.96") != std::string::npos);  // 3 down at 5 out
    drag(6, 2);  // the foot 5 down at 5 out: 45 degrees
    CHECK(!run.active());
    const ON_Brep* r = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(r && r->IsSolid());
    // Its far edge at 5 + 5 cos 45, 10 - 5 sin 45.
    const double c = 5 * std::cos(ON_PI / 4);
    CHECK(r && hasCorner(*r, P(5 + c, 0, 10 - c)));
}
