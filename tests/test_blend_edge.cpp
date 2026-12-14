// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BlendEdge (docs/commands/blend_edge.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FilletEdge.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
int edgeAt(const ON_Brep& b, const ON_3dPoint& m)
{
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].PointAt(b.m_E[e].Domain().Mid()).DistanceTo(m) < 1e-6) return e;
    return -1;
}
// Curvature of a curve at a parameter.
double curvatureAt(const ON_Curve& c, double t)
{
    ON_3dPoint p;
    ON_3dVector d1, d2;
    c.Ev2Der(t, p, d1, d2);
    const double l = d1.Length();
    return l > 0 ? ON_CrossProduct(d1, d2).Length() / (l * l * l) : 0;
}
}  // namespace

TEST(blend_edge_one_edge)
{
    auto b = box();
    const int front = edgeAt(*b, P(5, 0, 10));
    // 1: the top front edge, distance 2: closed; more is left than a chamfer's 980, less than nothing taken.
    auto r = dn::blendEdges(*b, {front}, 2, tol);
    CHECK(r.brep && r.failed.empty() && r.brep->IsSolid());
    if (!r.brep) return;
    const double v = dn::meshVolume(*r.brep);
    CHECK(v > 980.5 && v < 999.5);
    // 2: the blend face leaves the flat faces with no curvature: its section has none at its ends, some in between.
    const ON_BrepFace* blend = nullptr;
    for (int f = 0; f < r.brep->m_F.Count(); ++f)
        if (!r.brep->m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) blend = &r.brep->m_F[f];
    CHECK(blend != nullptr);
    if (!blend) return;
    const ON_Surface& s = *blend->SurfaceOf();
    bool found = false;
    for (int dir = 0; dir < 2 && !found; ++dir) {  // the section runs across the edge: the iso curve that is not straight
        std::unique_ptr<ON_Curve> iso(s.IsoCurve(dir, s.Domain(1 - dir).Mid()));
        if (!iso || iso->IsLinear(1e-6)) continue;
        found = true;
        const ON_Interval d = iso->Domain();
        CHECK(curvatureAt(*iso, d.Min()) < 1e-3 && curvatureAt(*iso, d.Max()) < 1e-3 && curvatureAt(*iso, d.Mid()) > 0.1);
        CHECK(iso->PointAtStart().DistanceTo(iso->PointAtEnd()) > 2.8 && iso->PointAtStart().DistanceTo(iso->PointAtEnd()) < 2.9);  // 2 by 2 across
    }
    CHECK(found);
}

TEST(blend_edge_several)
{
    auto b = box();
    // 3: two edges that do not meet: both blended, still closed.
    auto two = dn::blendEdges(*b, {edgeAt(*b, P(5, 0, 10)), edgeAt(*b, P(5, 10, 0))}, 2, tol);
    CHECK(two.brep && two.failed.empty() && two.brep->IsSolid());
    // 4: two edges meeting at a corner (the third edge there left sharp): done since card 34D (gap 3), the blends cut
    // each other there; a third on its own too.
    auto corner = dn::blendEdges(*b, {edgeAt(*b, P(5, 0, 10)), edgeAt(*b, P(10, 5, 10)), edgeAt(*b, P(5, 10, 0))}, 2, tol);
    CHECK(corner.brep && corner.failed.empty() && corner.brep->IsSolid());
    // Three blended edges meeting at one corner: done since card 39C1 (a corner patch, tests/test_batch39c1.cpp); the
    // fourth on its own too.
    auto three = dn::blendEdges(*b, {edgeAt(*b, P(5, 0, 10)), edgeAt(*b, P(10, 5, 10)), edgeAt(*b, P(10, 0, 5)), edgeAt(*b, P(5, 10, 0))}, 2, tol);
    CHECK(three.brep && three.failed.empty() && three.brep->IsSolid());
}

TEST(blend_edge_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box());
    const int front = edgeAt(*ON_Brep::Cast(doc.find(id)->geometry.get()), P(5, 0, 10));
    run.typed("BlendEdge");
    CHECK(run.active() && run.prompt().pickEdges && run.prompt().options[0].name == "Distance");
    run.input(dn::Input::pickedEdge(id, front, P(5, 0, 10)));
    run.typed("Distance");
    run.typed("2");
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const double v = dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get()));
    CHECK(v > 980.5 && v < 999.5);
    // 5: one undo.
    run.typed("Undo");
    CHECK(std::abs(dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())) - 1000) < 0.1);
}
