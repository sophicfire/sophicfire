// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SetPt (docs/commands/set_pt.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool same(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-9; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    std::vector<ON_3dPoint> pts(dn::ObjectId id) { return dn::controlPoints(*doc.find(id)->geometry); }
};
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
}  // namespace

TEST(set_pt_points_flat)
{
    Session s;
    ON_Polyline pl;
    for (auto p : {P(0, 0, 1), P(5, 2, 4), P(9, 1, -2)}) pl.Append(p);
    const auto id = s.doc.add(ON_PolylineCurve(pl));
    s.doc.setPointsOn(id, true);
    for (int i = 0; i < 3; ++i) s.doc.selectPoint(id, i);
    // 1: every vertex to z 0, x and y kept (the default is SetZ only).
    s.type({"SetPt"});
    CHECK(s.run.active() && s.run.prompt().options[2].value == "Yes" && s.run.prompt().options[0].value == "No");
    CHECK(!s.run.preview(P(3, 3, 0)).shapes.empty());
    s.type({"7,7,0"});
    CHECK(!s.run.active());
    const auto p = s.pts(id);
    CHECK(same(p[0], P(0, 0, 0)) && same(p[1], P(5, 2, 0)) && same(p[2], P(9, 1, 0)));
    // 7: one undo.
    s.type({"Undo"});
    CHECK(same(s.pts(id)[1], P(5, 2, 4)));
}

TEST(set_pt_objects)
{
    Session s;
    // 2: three point objects at z 1, 5, 9 to z 3.
    std::vector<dn::ObjectId> pts;
    for (double z : {1.0, 5.0, 9.0}) pts.push_back(s.doc.add(ON_Point(P(z, 2 * z, z))));
    s.doc.setSelection(pts);
    s.type({"SetPt", "0,0,3"});
    for (size_t i = 0; i < 3; ++i) {
        const ON_Point* q = ON_Point::Cast(s.doc.find(pts[i])->geometry.get());
        CHECK(q && std::abs(q->point.z - 3) < 1e-9 && std::abs(q->point.y - 2 * q->point.x) < 1e-9);
    }
    // 3: a box, X only, to x 20: moved whole, its middle at x 20, the same size.
    const auto b = s.doc.add(*box());
    s.doc.setSelection({b});
    s.type({"SetPt", "SetX", "SetZ", "20,0,0"});
    ON_BoundingBox bb;
    s.doc.find(b)->geometry->GetTightBoundingBox(bb);
    CHECK(std::abs(bb.Center().x - 20) < 1e-6 && std::abs(bb.m_max.x - bb.m_min.x - 10) < 1e-6 && std::abs(bb.Center().z - 5) < 1e-6);
    // 4: X and Y (remembered: SetX on, SetZ off) plus Y: to (5, 6, 7): x and y set, z kept.
    s.doc.setSelection({b});
    s.type({"SetPt", "SetY", "5,6,7"});
    s.doc.find(b)->geometry->GetTightBoundingBox(bb);
    CHECK(std::abs(bb.Center().x - 5) < 1e-6 && std::abs(bb.Center().y - 6) < 1e-6 && std::abs(bb.Center().z - 5) < 1e-6);
    // 6: none on: refused, nothing moves (and nothing is remembered from a run that did not finish).
    s.doc.setSelection({b});
    s.type({"SetPt", "SetX", "SetY"});
    s.type({"1,1,1"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    s.doc.find(b)->geometry->GetTightBoundingBox(bb);
    CHECK(std::abs(bb.Center().x - 5) < 1e-6);
    s.doc.setSelection({b});
    s.type({"SetPt"});
    CHECK(s.run.prompt().options[0].value == "Yes" && s.run.prompt().options[1].value == "Yes");
    // Back to the default (SetZ only) for the others: a finished run with it.
    s.type({"SetX", "SetY", "SetZ", "0,0,5"});
}

TEST(set_pt_cplane)
{
    // 5: Align=CPlane with the construction plane turned 90 degrees about x (its z is world -y): the point's world y set.
    Session s;
    const auto id = s.doc.add(ON_Point(P(1, 2, 3)));
    s.doc.setSelection({id});
    ON_Plane turned = ON_xy_plane;
    turned.Rotate(ON_PI / 2, ON_3dVector::XAxis);
    s.run.setCPlane(turned);
    s.type({"SetPt", "Align", "4,9,5"});  // typed in construction plane coordinates: world (4, -5, 9)
    const ON_Point* q = ON_Point::Cast(s.doc.find(id)->geometry.get());
    CHECK(q && same(q->point, P(1, -5, 3)));
    s.doc.setSelection({id});
    s.type({"SetPt", "Align", "0,0,0"});  // back to World for the others
}
