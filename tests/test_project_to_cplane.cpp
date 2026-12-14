// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ProjectToCPlane (docs/commands/project_to_cplane.md, section 5).
#include <cmath>
#include <memory>

#include "core/Annotation.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ProjectToCPlane.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void project(std::vector<dn::ObjectId> ids, bool keepInput = false)
    {
        if (!keepInput) {
            doc.setSelection(ids);
            run.typed("ProjectToCPlane");
            return;
        }
        doc.clearSelection();
        run.typed("ProjectToCPlane");
        run.typed("DeleteInput");
        doc.setSelection(ids);
        run.typed("");
    }
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id)->geometry.get(); }
};

ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox bb;
    g.GetBoundingBox(bb);
    return bb;
}

ON_PolylineCurve polyline(std::initializer_list<ON_3dPoint> pts)
{
    ON_3dPointArray a;
    for (const auto& p : pts) a.Append(p);
    return ON_PolylineCurve(a);
}
}  // namespace

TEST(project_cplane_1_2_polyline)
{
    Session s;
    const auto id = s.doc.add(polyline({P(0, 0, 1), P(5, 0, 3.5), P(5, 5, -2), P(0, 5, 0.001)}));
    s.project({id});
    CHECK(s.doc.objects().size() == 1 && s.doc.isSelected(id));
    const auto* pl = ON_PolylineCurve::Cast(s.geo(id));
    CHECK(pl && pl->PointCount() == 4);
    if (pl)
        for (int i = 0; i < 4; ++i) CHECK(near(pl->m_pline[i].z, 0));
    CHECK(pl && near(pl->m_pline[1].x, 5) && near(pl->m_pline[2].y, 5));
    CHECK(s.said.find("1 object projected to the construction plane.") != std::string::npos);
    // 8: one undo puts it back.
    s.run.typed("Undo");
    CHECK(near(ON_PolylineCurve::Cast(s.geo(id))->m_pline[1].z, 3.5));
    // 2: DeleteInput=No keeps the original and adds the flat one.
    s.project({id}, true);
    CHECK(s.doc.objects().size() == 2 && near(ON_PolylineCurve::Cast(s.geo(id))->m_pline[1].z, 3.5));
    const auto flat = s.doc.selected();
    CHECK(flat.size() == 1 && flat[0] != id && near(boxOf(*s.geo(flat[0])).m_max.z, 0));
    // The setting is remembered (for the tests after this one, turned back to Yes: this run replaces).
    s.project({id}, true);
    CHECK(s.doc.objects().size() == 2 && near(boxOf(*s.geo(id)).m_max.z, 0));
}

TEST(project_cplane_3_upright_circle)
{
    // 3: a circle standing in the xz plane (radius 5) falls onto a segment 10 long on z = 0.
    Session s;
    const auto id = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(2, 3, 4), ON_3dVector::XAxis, ON_3dVector::ZAxis), 5)));
    s.project({id});
    const auto* line = ON_LineCurve::Cast(s.geo(id));
    CHECK(line && near(line->m_line.Length(), 10) && near(line->m_line.from.z, 0) && near(line->m_line.to.z, 0) &&
          near(line->m_line.from.y, 3));
    // A flat circle above the plane stays a circle, moved down.
    const auto flat = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0, 7), 2)));
    s.project({flat});
    const auto* arc = ON_ArcCurve::Cast(s.geo(flat));
    CHECK(arc && near(arc->m_arc.Center().z, 0) && near(arc->m_arc.Radius(), 2));
    // A tilted circle becomes an ellipse in the plane (a NURBS curve, 10 wide and less deep).
    ON_Plane tilted(P(30, 0, 5), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 1));
    const auto tilt = s.doc.add(ON_ArcCurve(ON_Circle(tilted, 5)));
    s.project({tilt});
    const ON_BoundingBox bb = boxOf(*s.geo(tilt));
    CHECK(near(bb.m_max.x - bb.m_min.x, 10, 1e-4) && near(bb.m_max.y - bb.m_min.y, 10 / std::sqrt(2.0), 1e-4) &&
          near(bb.m_max.z, 0, 1e-9) && near(bb.m_min.z, 0, 1e-9));
}

TEST(project_cplane_4_point_and_text)
{
    Session s;
    const auto pt = s.doc.add(ON_Point(P(3, 4, 7)));
    ON_TextDot dot(P(1, 1, 5), L"A", nullptr);
    const auto d = s.doc.add(dot);
    // A text placed at z 5.
    ON_Plane at5 = ON_xy_plane;
    at5.SetOrigin(P(10, 10, 5));
    const auto t = s.doc.add(*dn::makeText("Plan", at5, 2.5));
    CHECK(ON_Text::Cast(s.geo(t)) && near(ON_Text::Cast(s.geo(t))->Plane().origin.z, 5));
    s.project({pt, d, t});
    CHECK(ON_Point::Cast(s.geo(pt)) && ON_Point::Cast(s.geo(pt))->point.DistanceTo(P(3, 4, 0)) < 1e-9);
    CHECK(ON_TextDot::Cast(s.geo(d)) && near(ON_TextDot::Cast(s.geo(d))->CenterPoint().z, 0));
    const auto* text = ON_Text::Cast(s.geo(t));
    CHECK(text && near(text->Plane().origin.z, 0) && near(text->Plane().zaxis.z, 1) && near(text->Plane().origin.x, 10));
    CHECK(s.said.find("3 objects projected") != std::string::npos);
}

TEST(project_cplane_5_6_skipped)
{
    Session s;
    ON_3dPoint c[8] = {P(0, 0, 0), P(2, 0, 0), P(2, 2, 0), P(0, 2, 0), P(0, 0, 2), P(2, 0, 2), P(2, 2, 2), P(0, 2, 2)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    const auto b = s.doc.add(*box);
    const auto crv = s.doc.add(ON_LineCurve(P(5, 0, 1), P(9, 0, 4)));
    s.project({b, crv});
    CHECK(near(boxOf(*s.geo(crv)).m_max.z, 0) && near(boxOf(*s.geo(b)).m_max.z, 2));
    CHECK(s.doc.selected().size() == 1 && s.doc.isSelected(crv));
    CHECK(s.said.find("1 surface skipped: use Make2D") != std::string::npos);
    // 6: an upright line would become a point: left alone, and said.
    const auto up = s.doc.add(ON_LineCurve(P(20, 0, 0), P(20, 0, 9)));
    s.project({up});
    CHECK(near(boxOf(*s.geo(up)).m_max.z, 9) && s.said.find("1 curve would become a point") != std::string::npos);
}

TEST(project_cplane_7_front_plane)
{
    // 7: the Front construction plane (normal along y): every point's y becomes 0.
    Session s;
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));
    std::vector<ON_3dPoint> pts = {P(0, 1, 0), P(2, -3, 1), P(4, 2, 3), P(6, 5, 1)};
    ON_NurbsCurve c;
    c.CreateClampedUniformNurbs(3, 4, 4, pts.data());
    const auto id = s.doc.add(c);
    s.project({id});
    const ON_BoundingBox bb = boxOf(*s.geo(id));
    CHECK(near(bb.m_min.y, 0) && near(bb.m_max.y, 0) && near(bb.m_max.x, 6));
}

TEST(project_cplane_polyline_upright_steps)
{
    // A polyline with an upright step loses the doubled point; a zigzag standing in a wall falls onto a segment.
    std::unique_ptr<ON_Geometry> out;
    const ON_PolylineCurve stairs = polyline({P(0, 0, 0), P(2, 0, 0), P(2, 0, 1), P(2, 3, 1)});
    CHECK(dn::flattenOnto(stairs, ON_xy_plane, 0.001, out) == dn::Flattened::Done);
    const auto* pl = ON_PolylineCurve::Cast(out.get());
    CHECK(pl && pl->PointCount() == 3);
    const ON_PolylineCurve zigzag = polyline({P(0, 0, 0), P(4, 0, 2), P(1, 0, 4), P(6, 0, 1)});
    CHECK(dn::flattenOnto(zigzag, ON_xy_plane, 0.001, out) == dn::Flattened::Done);
    const auto* seg = ON_LineCurve::Cast(out.get());
    CHECK(seg && near(seg->m_line.Length(), 6));
}
