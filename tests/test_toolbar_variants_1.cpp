// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Toolbar variants (1): Fillet / Chamfer Repeat, PointCloud Add / Remove, BlendCrv Edges
// (docs/commands/toolbar_variants_1.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId line(double x0, double y0, double x1, double y1) { return doc.add(ON_LineCurve(P(x0, y0), P(x1, y1))); }
    void pick(dn::ObjectId id, double x, double y) { run.input(dn::Input::pickedCurve(id, P(x, y))); }
    template <class T>
    size_t count() const
    {
        size_t n = 0;
        for (const auto& o : doc.objects()) n += T::Cast(o.geometry.get()) != nullptr;
        return n;
    }
    size_t undoSteps()
    {
        size_t n = 0;
        while (doc.canUndo() && doc.undo()) ++n;
        return n;
    }
};

// Three separate right-angle corners, each of two lines meeting at (20 k, 0).
void corners(Session& s, dn::ObjectId (&a)[3], dn::ObjectId (&b)[3])
{
    for (int k = 0; k < 3; ++k) {
        a[k] = s.line(20 * k, 0, 20 * k + 10, 0);
        b[k] = s.line(20 * k, 0, 20 * k, 10);
    }
}

ON_PointCloud row(int n, double y = 0)
{
    ON_PointCloud c;
    for (int i = 0; i < n; ++i) c.m_P.Append(P(i, y));
    return c;
}
}  // namespace

// 1: Fillet Repeat, three corners: three arcs, three undo steps, Esc ends (the corners stay).
TEST(toolbar_variants_1_fillet_repeat)
{
    Session s;
    dn::ObjectId a[3], b[3];
    corners(s, a, b);
    CHECK(s.run.start("Fillet", "Repeat"));
    CHECK(has(s.run.promptLine(), "Repeat=Yes"));
    s.type({"2"});
    for (int k = 0; k < 3; ++k) {
        s.pick(a[k], 20 * k + 5, 0);
        s.pick(b[k], 20 * k, 5);
        CHECK(s.run.active());  // waits for the next pair
    }
    CHECK(s.count<ON_ArcCurve>() == 3);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
    CHECK(s.count<ON_ArcCurve>() == 3);  // Esc keeps what was made
    CHECK(has(s.said, "3 corners made."));
    // One undo step per corner.
    CHECK(s.doc.undo() && s.count<ON_ArcCurve>() == 2);
    CHECK(s.undoSteps() == 2);
    CHECK(s.count<ON_ArcCurve>() == 0);
}

// The plain Fillet still ends after one corner; the Repeat option turns it on from the command line.
TEST(toolbar_variants_1_fillet_repeat_option)
{
    Session s;
    dn::ObjectId a[3], b[3];
    corners(s, a, b);
    s.type({"Fillet"});
    CHECK(has(s.run.promptLine(), "Repeat=No"));
    s.pick(a[0], 5, 0);
    s.pick(b[0], 0, 5);
    CHECK(!s.run.active());
    s.type({"Fillet", "Repeat"});
    CHECK(has(s.run.promptLine(), "Repeat=Yes"));
    s.pick(a[1], 25, 0);
    s.pick(b[1], 20, 5);
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.count<ON_ArcCurve>() == 2);
    // Not kept: the next Fillet is plain again.
    s.type({"Fillet"});
    CHECK(has(s.run.promptLine(), "Repeat=No"));
    s.run.input(dn::Input::escape());
}

// 2: Chamfer Repeat, the same with chamfer lines.
TEST(toolbar_variants_1_chamfer_repeat)
{
    Session s;
    dn::ObjectId a[3], b[3];
    corners(s, a, b);
    const size_t lines = s.count<ON_LineCurve>();
    CHECK(s.run.start("Chamfer", "Repeat"));
    s.type({"1"});
    for (int k = 0; k < 3; ++k) {
        s.pick(a[k], 20 * k + 5, 0);
        s.pick(b[k], 20 * k, 5);
        CHECK(s.run.active());
    }
    CHECK(s.count<ON_LineCurve>() == lines + 3);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.count<ON_LineCurve>() == lines + 3);
    CHECK(s.undoSteps() == 3);
    CHECK(s.count<ON_LineCurve>() == lines);
}

// A half-picked pair at Esc is dropped; the corners before it stay.
TEST(toolbar_variants_1_repeat_escape_mid_pair)
{
    Session s;
    dn::ObjectId a[3], b[3];
    corners(s, a, b);
    CHECK(s.run.start("Fillet", "Repeat"));
    s.pick(a[0], 5, 0);
    s.pick(b[0], 0, 5);
    s.pick(a[1], 25, 0);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.count<ON_ArcCurve>() == 1);
    CHECK(s.doc.selected().empty());
    CHECK(s.undoSteps() == 1);
}

// 3: PointCloud Add five points: the cloud has five more, the point objects are gone.
TEST(toolbar_variants_1_point_cloud_add)
{
    Session s;
    const auto cloud = s.doc.add(row(4));
    std::vector<dn::ObjectId> pts;
    for (int i = 0; i < 5; ++i) pts.push_back(s.doc.add(ON_Point(P(i, 5))));
    CHECK(s.run.start("PointCloud", "Add"));
    s.doc.setSelection({cloud});
    s.run.input(dn::Input::enter());
    CHECK(s.run.active() && has(s.run.promptLine(), "DeleteInput=Yes"));
    s.doc.setSelection(pts);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto* c = ON_PointCloud::Cast(s.doc.find(cloud)->geometry.get());
    CHECK(c && c->m_P.Count() == 9);
    CHECK(s.count<ON_Point>() == 0);
    CHECK(has(s.said, "5 points added"));
    // One undo step puts it all back.
    CHECK(s.doc.undo());
    CHECK(ON_PointCloud::Cast(s.doc.find(cloud)->geometry.get())->m_P.Count() == 4 && s.count<ON_Point>() == 5);
}

// DeleteInput=No keeps the points; colours and normals are carried with the added points.
TEST(toolbar_variants_1_point_cloud_add_keeps_attributes)
{
    Session s;
    ON_PointCloud target = row(2);
    target.m_C.Append(ON_Color(255, 0, 0)), target.m_C.Append(ON_Color(255, 0, 0));
    target.m_N.Append(ON_3dVector::ZAxis), target.m_N.Append(ON_3dVector::ZAxis);
    ON_PointCloud other = row(3, 4);
    other.m_C.Append(ON_Color(0, 0, 255)), other.m_C.Append(ON_Color(0, 0, 255)), other.m_C.Append(ON_Color(0, 0, 255));
    const auto cloud = s.doc.add(target);
    const auto more = s.doc.add(other);
    const auto pt = s.doc.add(ON_Point(P(9, 9)));
    s.doc.setSelection({cloud});  // preselected: taken as the cloud to add to
    CHECK(s.run.start("PointCloud", "Add Points"));
    s.type({"DeleteInput"});
    CHECK(has(s.run.promptLine(), "DeleteInput=No"));
    s.doc.setSelection({more, pt});
    s.run.input(dn::Input::enter());
    const auto* c = ON_PointCloud::Cast(s.doc.find(cloud)->geometry.get());
    CHECK(c && c->m_P.Count() == 6 && c->HasPointColors() && c->HasPointNormals());
    CHECK(c && c->m_C[2] == ON_Color(0, 0, 255) && c->m_C[0] == ON_Color(255, 0, 0));
    CHECK(c && c->m_N[0] == ON_3dVector::ZAxis && c->m_N[3].IsZero());
    CHECK(s.doc.find(more) && s.doc.find(pt));  // kept
    // DeleteInput is remembered once a run finishes.
    s.doc.clearSelection();
    CHECK(s.run.start("PointCloud", "Add"));
    s.doc.setSelection({cloud});
    s.run.input(dn::Input::enter());
    CHECK(has(s.run.promptLine(), "DeleteInput=No"));
    s.run.input(dn::Input::escape());
}

// 4: PointCloud Remove three points picked as control points: the cloud has three fewer.
TEST(toolbar_variants_1_point_cloud_remove)
{
    Session s;
    ON_PointCloud src = row(10);
    for (int i = 0; i < 10; ++i) src.m_C.Append(ON_Color(i, 0, 0));
    const auto cloud = s.doc.add(src);
    CHECK(s.run.start("PointCloud", "Remove"));
    s.doc.setSelection({cloud});
    s.run.input(dn::Input::enter());
    // Its points are shown (as PointsOn shows them) to be picked.
    CHECK(s.run.active() && s.doc.pointsOn(cloud) && s.run.prompt().pickPoints);
    CHECK(dn::controlPoints(*s.doc.find(cloud)->geometry).size() == 10);
    for (int i : {2, 3, 7}) s.doc.selectPoint(cloud, i);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto* c = ON_PointCloud::Cast(s.doc.find(cloud)->geometry.get());
    CHECK(c && c->m_P.Count() == 7 && c->HasPointColors());
    CHECK(c && c->m_P[2] == P(4, 0) && c->m_C[2] == ON_Color(4, 0, 0));
    CHECK(!s.doc.pointsOn(cloud));  // turned off again: this run turned them on
    CHECK(has(s.said, "3 points removed"));
}

// Removing every point deletes the cloud; Esc leaves it as it was.
TEST(toolbar_variants_1_point_cloud_remove_all)
{
    Session s;
    const auto cloud = s.doc.add(row(3));
    s.doc.setSelection({cloud});
    CHECK(s.run.start("PointCloud", "Remove"));
    s.run.input(dn::Input::escape());
    CHECK(s.doc.find(cloud) && !s.doc.pointsOn(cloud));
    s.doc.setSelection({cloud});
    s.type({"PointCloud", "Remove"});
    for (int i = 0; i < 3; ++i) s.doc.selectPoint(cloud, i);
    s.run.input(dn::Input::enter());
    CHECK(!s.doc.find(cloud));
}

// PointsOn shows a point cloud's points, and moving them keeps the cloud a cloud.
TEST(toolbar_variants_1_points_on_point_cloud)
{
    Session s;
    const auto cloud = s.doc.add(row(4));
    s.doc.setSelection({cloud});
    s.type({"PointsOn"});
    CHECK(s.doc.pointsOn(cloud));
    CHECK(has(s.said, "1 point cloud"));
    std::vector<ON_3dPoint> pts = dn::controlPoints(*s.doc.find(cloud)->geometry);
    pts[1] = P(1, 5);
    auto g = dn::withControlPoints(*s.doc.find(cloud)->geometry, pts);
    const auto* c = g ? ON_PointCloud::Cast(g.get()) : nullptr;
    CHECK(c && c->m_P.Count() == 4 && c->m_P[1] == P(1, 5));
    CHECK(dn::controlPolygons(*s.doc.find(cloud)->geometry).empty());
}

// 5: BlendCrv Edges between two surfaces' edges: the blend starts and ends at the edges' ends, along them.
TEST(toolbar_variants_1_blend_crv_edges)
{
    Session s;
    auto plane = [&](double x0) {
        ON_PlaneSurface* ps = new ON_PlaneSurface(ON_Plane(P(x0, 0), ON_3dVector::ZAxis));
        ps->SetExtents(0, ON_Interval(0, 10), true);
        ps->SetExtents(1, ON_Interval(0, 10), true);
        ON_Brep b;
        ON_Surface* srf = ps;
        b.Create(srf);
        return s.doc.add(b);
    };
    const auto A = plane(0), B = plane(20);
    // The edge of each along x = const nearest the other surface.
    auto edgeAt = [&](dn::ObjectId id, double x) {
        const auto* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
        for (int e = 0; e < b->m_E.Count(); ++e) {
            const ON_3dPoint m = b->m_E[e].PointAt(b->m_E[e].Domain().Mid());
            if (std::abs(m.x - x) < 1e-9) return e;
        }
        return -1;
    };
    const int ea = edgeAt(A, 10), eb = edgeAt(B, 20);
    CHECK(ea >= 0 && eb >= 0);
    // Plain BlendCrv (the everyday button) takes surface edges too (marked 20261114-092843: they were refused).
    CHECK(s.run.start("BlendCrv", ""));
    CHECK(s.run.prompt().curveUnderCursor);
    s.run.input(dn::Input::pickedEdge(A, ea, P(10, 9)));
    s.run.input(dn::Input::pickedEdge(B, eb, P(20, 9)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const ON_Curve* blend = nullptr;
    for (const auto& o : s.doc.objects())
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) blend = c;
    CHECK(blend != nullptr);
    if (!blend) return;
    CHECK(blend->PointAtStart().DistanceTo(P(10, 10)) < 1e-9);
    CHECK(blend->PointAtEnd().DistanceTo(P(20, 10)) < 1e-9);
    // Tangent to each edge where it meets it.
    const ON_3dVector t0 = blend->TangentAt(blend->Domain()[0]), t1 = blend->TangentAt(blend->Domain()[1]);
    CHECK(ON_CrossProduct(t0, ON_3dVector::YAxis).Length() < 1e-9 && t0.y > 0);
    CHECK(ON_CrossProduct(t1, ON_3dVector::YAxis).Length() < 1e-9 && t1.y < 0);
    CHECK(s.doc.objects().size() == 3);  // the surfaces stay as they were
}

// BlendCrv takes curve ends and surface edges alike, whichever way it is started (the "Edges" button too); the old
// Edges option is still understood when typed, and changes nothing.
TEST(toolbar_variants_1_blend_crv_edges_option)
{
    Session s;
    s.type({"BlendCrv"});
    CHECK(s.run.prompt().curveUnderCursor && !has(s.run.promptLine(), "Edges="));
    s.type({"Edges"});
    CHECK(s.run.prompt().curveUnderCursor);
    s.run.input(dn::Input::escape());
    CHECK(s.run.start("BlendCrv", "Edges"));
    CHECK(s.run.prompt().curveUnderCursor);
    s.run.input(dn::Input::escape());
}
