// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveUntrimmedFace (docs/commands/move_untrimmed_face.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MoveEdge.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
int top(const ON_Brep& b)
{
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (b.m_F[f].BoundingBox().m_min.z > b.BoundingBox().m_max.z - 1e-6) return f;
    return -1;
}
bool allFlat(const ON_Brep& b)
{
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (!b.m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) return false;
    return true;
}
}  // namespace

TEST(move_untrimmed_face_core)
{
    auto b = box();
    const int t = top(*b);
    // 1: the top across by 5: a parallelepiped, every face flat, still 1000.
    auto a = dn::moveFaceCorners(*b, {t}, ON_3dVector(5, 0, 0), tol);
    CHECK(a.brep && a.brep->IsSolid() && allFlat(*a.brep) && near(dn::meshVolume(*a.brep), 1000));
    // 2: up 5: 1500.
    auto up = dn::moveFaceCorners(*b, {t}, ON_3dVector(0, 0, 5), tol);
    CHECK(up.brep && near(dn::meshVolume(*up.brep), 1500));
    // 3: by (3, 4, 2): sides still flat, 1200.
    auto s = dn::moveFaceCorners(*b, {t}, ON_3dVector(3, 4, 2), tol);
    CHECK(s.brep && s.brep->IsSolid() && allFlat(*s.brep) && near(dn::meshVolume(*s.brep), 1200));
    // 4: down 15, through the bottom: refused.
    auto down = dn::moveFaceCorners(*b, {t}, ON_3dVector(0, 0, -15), tol);
    CHECK(!down.brep && !down.why.empty());
}

TEST(move_untrimmed_face_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box());
    const int t = top(*ON_Brep::Cast(doc.find(id)->geometry.get()));
    run.typed("MoveUntrimmedFace");
    CHECK(run.active() && run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(id, t, P(5, 5, 10)));
    CHECK(run.preview(P(5, 5, 10)).curves.size() == 4);  // the face picked, highlighted
    run.input(dn::Input::enter());
    run.typed("0,0,10");
    // Without a snap the cursor stays at the start point's height (in the Top view it would drop to z 0 and turn
    // the top over: no preview).
    CHECK(run.prompt().dragThrough && run.prompt().dragThrough->DistanceTo(P(0, 0, 10)) < 1e-9);
    CHECK(!run.preview(P(5, 0, 10)).curves.empty());
    // 5: a distance alone: along the top's outward normal, 3: 1300.
    run.typed("3");
    CHECK(!run.active() && near(dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 1300));
    // 6: one undo.
    run.typed("Undo");
    CHECK(near(dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 1000));
}
