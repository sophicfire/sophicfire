// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Silhouette, PointGrid, MarkFoci, DrapePt, DupMeshEdge, ExtendDynamic, PointCloudSection, PointCloudContour
// (docs/commands/curve_point_more.md, section 5).
#include <algorithm>
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Conics.h"
#include "core/CurveMath.h"
#include "core/CurvePointMore.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    template <class T> std::vector<const T*> made() const
    {
        std::vector<const T*> out;
        for (dn::ObjectId id : doc.selected())
            if (const auto* d = T::Cast(doc.find(id)->geometry.get())) out.push_back(d);
        return out;
    }
};

double len_(const ON_Curve& c) { return dn::arcLength(c, c.Domain()[0], c.Domain()[1]); }

template <class F> double worst(const ON_Curve& c, F off, int n = 400)
{
    double w = 0;
    for (int i = 0; i <= n; ++i) w = std::max(w, off(c.PointAt(c.Domain().ParameterAt(double(i) / n))));
    return w;
}

// A mesh box without its top: 8 shared corners, 5 quads.
ON_Mesh openBox()
{
    ON_Mesh m;
    const double c[8][3] = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 5}, {10, 0, 5}, {10, 10, 5}, {0, 10, 5}};
    for (const auto& v : c) m.SetVertex(m.VertexCount(), ON_3dPoint(v[0], v[1], v[2]));
    const int f[5][4] = {{0, 3, 2, 1}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 5; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    m.ComputeVertexNormals();
    return m;
}

// A hemisphere of radius r round the origin (the upper half), as a surface of revolution.
ON_Brep* hemisphere(double r)
{
    ON_Arc quarter(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis), r, ON_PI / 2);
    auto* rs = new ON_RevSurface();
    rs->m_curve = new ON_ArcCurve(quarter);
    rs->m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rs->m_angle = ON_Interval(0, 2 * ON_PI);
    rs->m_t = rs->m_angle;
    return ON_BrepRevSurface(rs, false, false);
}

// Points over a cylinder round the X axis, radius r, from x = 0 to `length`, about `step` apart.
ON_PointCloud cylinderCloud(double r, double length, double step)
{
    ON_PointCloud c;
    const int around = int(std::round(2 * ON_PI * r / step));
    for (double x = 0; x <= length + 1e-9; x += step)
        for (int k = 0; k < around; ++k) {
            const double a = 2 * ON_PI * k / around;
            c.m_P.Append(ON_3dPoint(x, r * std::cos(a), r * std::sin(a)));
        }
    return c;
}
}  // namespace

// Row 1: a sphere seen from Top: one circle, its radius the sphere's (within the outline's tolerance).
TEST(curve_silhouette_sphere_top)
{
    Session s;
    const double tol = 10 * s.doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(P(3, 4, 2), 5)));
    const auto id = s.doc.add(*b);
    s.doc.setSelection({id});
    s.run.typed("Silhouette");
    CHECK(!s.run.active());
    auto out = s.made<ON_Curve>();
    CHECK(out.size() == 1);
    if (out.size() != 1) return;
    CHECK(out[0]->IsClosed());
    CHECK(worst(*out[0], [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x - 3, p.y - 4) - 5) + std::abs(p.z - 2); }) < tol);
}

// A box from Top: its outline is the square round its top (the vertical faces are edge-on), as one closed curve.
TEST(curve_silhouette_box_and_mesh)
{
    Session s;
    ON_Mesh m = openBox();
    const auto id = s.doc.add(m);
    s.doc.setSelection({id});
    s.run.typed("Silhouette");
    auto out = s.made<ON_Curve>();
    // The open top rim is an open edge; the rim is also where the bottom (seen) meets the walls: one square.
    CHECK(out.size() == 1);
    if (out.empty()) return;
    CHECK(out[0]->IsClosed());
    const double len = len_(*out[0]);
    CHECK(std::abs(len - 40) < 1e-6);
}

// Row 2: PointGrid 3 rows, 4 columns, spacing 10: 12 points, one group.
TEST(curve_point_grid)
{
    Session s;
    s.run.typed("PointGrid");
    s.run.input(dn::Input::typed("Rows=3"));
    s.run.input(dn::Input::typed("Columns=4"));
    s.run.input(dn::Input::typed("XSpacing"));
    s.run.input(dn::Input::typed("10"));
    s.run.input(dn::Input::typed("YSpacing=10"));
    s.run.input(dn::Input::picked(P(1, 2)));
    CHECK(!s.run.active());
    const auto pts = s.made<ON_Point>();
    CHECK(pts.size() == 12);
    std::vector<dn::ObjectId> ids = s.doc.selected();
    CHECK(ids.size() == 12);
    const auto& g = s.doc.find(ids[0])->groups;
    CHECK(g.size() == 1);
    for (dn::ObjectId id : ids) CHECK(s.doc.find(id)->groups == g);
    CHECK(s.doc.groupMembers(g[0].id).size() == 12);
    double maxX = 0, maxY = 0;
    for (const auto* p : pts) maxX = std::max(maxX, p->point.x), maxY = std::max(maxY, p->point.y);
    CHECK(std::abs(maxX - 31) < 1e-9 && std::abs(maxY - 22) < 1e-9);
}

// Row 3: an ellipse of half-axes 5 and 3: foci at +-4.
TEST(curve_mark_foci_ellipse)
{
    Session s;
    ON_NurbsCurve n;
    ON_Ellipse(ON_xy_plane, 5, 3).GetNurbForm(n);
    const auto id = s.doc.add(n);
    s.doc.setSelection({id});
    s.run.typed("MarkFoci");
    const auto pts = s.made<ON_Point>();
    CHECK(pts.size() == 2);
    if (pts.size() != 2) return;
    const double tol = s.doc.absoluteTolerance();
    const ON_3dPoint a = pts[0]->point, b = pts[1]->point;
    CHECK((a.DistanceTo(P(4, 0)) < tol && b.DistanceTo(P(-4, 0)) < tol) ||
          (a.DistanceTo(P(-4, 0)) < tol && b.DistanceTo(P(4, 0)) < tol));
}

// Parabolas and hyperbolas (and a tilted ellipse); a free curve is not a conic.
TEST(curve_mark_foci_other_conics)
{
    const double tol = 0.001;
    dn::ParabolaShape ps{P(1, 2, 3), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), 2.5};
    auto par = dn::parabolaCurve(ps, -6, 4);
    auto f = dn::conicFoci(*par, tol);
    CHECK(f.kind == "parabola" && f.foci.size() == 1);
    if (!f.foci.empty()) CHECK(f.foci[0].DistanceTo(ps.focus()) < tol);

    dn::HyperbolaShape hs{ON_Plane(P(0, 0, 1), ON_3dVector(1, 1, 0), ON_3dVector(-1, 1, 0)), 3, 4};
    auto hyp = dn::hyperbolaBranch(hs, 6, false);
    f = dn::conicFoci(*hyp, tol);
    CHECK(f.kind == "hyperbola" && f.foci.size() == 2);
    const ON_3dPoint f1 = hs.plane.PointAt(5, 0), f2 = hs.plane.PointAt(-5, 0);
    if (f.foci.size() == 2)
        CHECK((f.foci[0].DistanceTo(f1) < tol && f.foci[1].DistanceTo(f2) < tol) ||
              (f.foci[0].DistanceTo(f2) < tol && f.foci[1].DistanceTo(f1) < tol));

    ON_NurbsCurve e;
    ON_Ellipse(ON_Plane(P(10, 0, 0), ON_3dVector(0, 1, 1)), 13, 5).GetNurbForm(e);
    f = dn::conicFoci(e, tol);
    CHECK(f.kind == "ellipse" && f.foci.size() == 2);
    for (const auto& p : f.foci) CHECK(std::abs(p.DistanceTo(P(10, 0, 0)) - 12) < tol);

    ON_3dPoint cv[5] = {P(0, 0), P(2, 3), P(4, -1), P(6, 4), P(9, 0)};
    ON_NurbsCurve wave;
    wave.Create(3, false, 4, 5);
    for (int i = 0; i < 5; ++i) wave.SetCV(i, cv[i]);
    wave.MakeClampedUniformKnotVector();
    CHECK(dn::conicFoci(wave, tol).foci.empty());

    Session s;
    s.doc.setSelection({s.doc.add(wave)});
    s.run.typed("MarkFoci");
    CHECK(s.said.find("not ellipses") != std::string::npos);
}

// Row 4: DrapePt on a hemisphere, spacing 1: every point lies on it.
TEST(curve_drape_pt_hemisphere)
{
    Session s;
    std::unique_ptr<ON_Brep> b(hemisphere(5));
    const auto id = s.doc.add(*b);
    s.doc.setSelection({id});
    s.run.typed("DrapePt");
    s.run.input(dn::Input::typed("Spacing=1"));
    s.run.input(dn::Input::picked(P(-6, -6, 10)));
    s.run.input(dn::Input::picked(P(6, 6, 10)));
    CHECK(!s.run.active());
    const auto pts = s.made<ON_Point>();
    // The grid points over the disc of radius 5 (x, y whole numbers from -6 to 6): all strictly inside land; those
    // exactly on the rim may slip past the display mesh's edge.
    size_t inside = 0, rim = 0;
    for (int x = -6; x <= 6; ++x)
        for (int y = -6; y <= 6; ++y)
            if (x * x + y * y < 25) ++inside;
            else if (x * x + y * y == 25) ++rim;
    CHECK(pts.size() >= inside && pts.size() <= inside + rim);
    const double tol = s.doc.absoluteTolerance();
    for (const auto* p : pts) {
        CHECK(std::abs(p->point.DistanceTo(ON_3dPoint::Origin) - 5) < tol);
        CHECK(p->point.z >= -tol);
        CHECK(std::abs(p->point.x - std::round(p->point.x)) < 1e-9);  // straight down from the grid
    }
    CHECK(s.doc.find(s.doc.selected()[0])->groups.size() == 1);
}

// Row 5: an open box mesh: one closed polyline round the opening.
TEST(curve_dup_mesh_edge_naked)
{
    Session s;
    const auto id = s.doc.add(openBox());
    // Card 75D: Edges given, not left by a test before (it is remembered; test_batch29_mesh_subd sets All): nothing
    // selected first, the option typed, then the mesh and Enter.
    s.doc.clearSelection();
    s.run.typed("DupMeshEdge");
    s.run.input(dn::Input::typed("Edges=Naked"));
    s.doc.setSelection({id});
    s.run.input(dn::Input::enter());
    auto out = s.made<ON_Curve>();
    CHECK(out.size() == 1);
    if (out.empty()) return;
    CHECK(out[0]->IsClosed());
    const auto* pl = ON_PolylineCurve::Cast(out[0]);
    CHECK(pl && pl->PointCount() == 5);
    for (int i = 0; pl && i < pl->PointCount(); ++i) CHECK(std::abs(pl->m_pline[i].z - 5) < 1e-12);

    // Edges=All: every edge of the box (16) taken, in runs.
    s.doc.setSelection({id});
    s.run.typed("DupMeshEdge");  // runs at once on the selection, Naked remembered
    s.doc.clearSelection();
    s.run.typed("DupMeshEdge");
    s.run.input(dn::Input::typed("Edges=All"));
    s.doc.setSelection({id});
    s.run.input(dn::Input::enter());
    double total = 0;
    for (const auto* c : s.made<ON_Curve>()) {
        const double l = len_(*c);
        total += l;
    }
    CHECK(std::abs(total - (4 * 10 + 4 * 10 + 4 * 5)) < 1e-9);

    // Unwelded: the same box with the bottom's corners its own copies: the bottom's rim is unwelded too.
    ON_Mesh m = openBox();
    for (int c = 0; c < 4; ++c) {
        m.SetVertex(8 + c, ON_3dPoint(m.Vertex(c)));
        m.m_F[0].vi[c] = 8 + c;
    }
    m.m_F[0].vi[0] = 8, m.m_F[0].vi[1] = 11, m.m_F[0].vi[2] = 10, m.m_F[0].vi[3] = 9;
    m.ComputeVertexNormals();
    auto unwelded = dn::meshEdgeCurves(m, dn::MeshEdges::Unwelded);
    double ul = 0;
    for (const auto& c : unwelded) {
        const double l = len_(*c);
        ul += l;
    }
    CHECK(std::abs(ul - 80) < 1e-9);  // the open rim and the bottom's rim
    CHECK(dn::meshEdgeCurves(m, dn::MeshEdges::Naked).size() == 1);
}

// Row 6: a cloud on a cylinder cut across: one curve, near a circle.
TEST(curve_point_cloud_section_cylinder)
{
    Session s;
    const auto id = s.doc.add(cylinderCloud(5, 10, 0.25));
    s.doc.setSelection({id});
    s.run.typed("PointCloudSection");
    // From Top: a line across the cylinder's axis (X) makes the plane x = 5.
    s.run.input(dn::Input::picked(P(5, -8)));
    s.run.input(dn::Input::picked(P(5, 8)));
    CHECK(!s.run.active());
    auto out = s.made<ON_Curve>();
    CHECK(out.size() == 1);
    if (out.empty()) return;
    CHECK(out[0]->IsClosed());
    CHECK(worst(*out[0], [](const ON_3dPoint& p) { return std::abs(std::hypot(p.y, p.z) - 5) + std::abs(p.x - 5); }) < 0.05);
    CHECK(s.said.find("Broken") == std::string::npos);
}

// Thickness: sparse in one place it breaks there and says so; Contour gives one ring per plane.
TEST(curve_point_cloud_breaks_and_contour)
{
    // A cylinder cloud with a quarter of its points taken away near the top: the ring breaks once.
    ON_PointCloud full = cylinderCloud(5, 10, 0.25), gapped;
    for (int i = 0; i < full.PointCount(); ++i)
        if (!(full.m_P[i].z > 4 && std::abs(full.m_P[i].y) < 2)) gapped.m_P.Append(full.m_P[i]);
    const double sp = dn::averageSpacing(gapped);
    CHECK(sp > 0.2 && sp < 0.3);
    auto sec = dn::cloudSection(gapped, ON_Plane(P(5, 0, 0), ON_3dVector::XAxis), 2 * sp, sp);
    CHECK(sec.curves.size() == 1);
    if (!sec.curves.empty()) CHECK(!sec.curves[0]->IsClosed());
    CHECK(sec.breaks == 1);
    {
        Session g;
        g.doc.setSelection({g.doc.add(gapped)});
        g.run.typed("PointCloudSection");
        g.run.input(dn::Input::picked(P(5, -8)));
        g.run.input(dn::Input::picked(P(5, 8)));
        CHECK(g.said.find("Broken in 1 place") != std::string::npos);
    }

    Session s;
    const auto id = s.doc.add(full);
    s.doc.setSelection({id});
    s.run.typed("PointCloudContour");
    s.run.input(dn::Input::typed("Thickness=0.4"));
    s.run.input(dn::Input::picked(P(0, 0)));
    s.run.input(dn::Input::picked(P(1, 0)));
    s.run.input(dn::Input::typed("2.5"));
    CHECK(!s.run.active());
    auto out = s.made<ON_Curve>();
    CHECK(out.size() == 5);  // x = 0, 2.5, 5, 7.5, 10
    for (const auto* c : out) CHECK(c->IsClosed());
}

// Row 7: a line ExtendDynamic by 5: 5 longer, still a line.
TEST(curve_extend_dynamic_line)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.run.typed("ExtendDynamic");
    s.run.input(dn::Input::pickedCurve(id, P(9.5, 0)));
    s.run.input(dn::Input::typed("5"));
    CHECK(!s.run.active());
    const auto* c = ON_Curve::Cast(s.doc.find(id)->geometry.get());
    const double len = len_(*c);
    CHECK(std::abs(len - 15) < 1e-9);
    CHECK(c->PointAtEnd().DistanceTo(P(15, 0)) < 1e-9 && c->PointAtStart().DistanceTo(P(0, 0)) < 1e-9);
    CHECK(c->IsLinear());

    // At the start, by dragging: the length is how far the point lies ahead along the tangent.
    s.run.typed("ExtendDynamic");
    s.run.input(dn::Input::pickedCurve(id, P(0.5, 0)));
    s.run.input(dn::Input::picked(P(-2, 3)));
    c = ON_Curve::Cast(s.doc.find(id)->geometry.get());
    CHECK(c->PointAtStart().DistanceTo(P(-2, 0)) < 1e-9);
}

// Smooth on an arc stays on its circle; Arc on a free curve follows the end's curvature; Line adds a tangent line.
TEST(curve_extend_dynamic_kinds)
{
    const double tol = 0.001;
    std::string why;
    ON_ArcCurve arc(ON_Arc(ON_Circle(P(0, 0), 4), ON_PI / 2));
    auto r = dn::extendByLength(arc, true, 2, dn::ExtendKind::Smooth, tol, why);
    CHECK(r != nullptr);
    if (r) {
        const double len = len_(*r);
        CHECK(std::abs(len - (2 * ON_PI + 2)) < tol);
        CHECK(worst(*r, [](const ON_3dPoint& p) { return std::abs(p.DistanceTo(ON_3dPoint::Origin) - 4); }) < 1e-6);
    }
    ON_3dPoint cv[4] = {P(0, 0), P(3, 2), P(6, 1), P(9, 4)};
    ON_NurbsCurve n;
    n.Create(3, false, 4, 4);
    for (int i = 0; i < 4; ++i) n.SetCV(i, cv[i]);
    n.MakeClampedUniformKnotVector();
    for (auto kind : {dn::ExtendKind::Smooth, dn::ExtendKind::Line, dn::ExtendKind::Arc}) {
        auto e = dn::extendByLength(n, true, 3, kind, tol, why);
        CHECK(e != nullptr);
        if (!e) continue;
        double before = 0, after = 0;
        before = len_(n);
        after = len_(*e);
        CHECK(std::abs(after - before - 3) < tol);
        // Smooth at the joint: the tangent carries on.
        const double t = dn::closestParameter(*e, n.PointAtEnd());
        CHECK(e->PointAt(t).DistanceTo(n.PointAtEnd()) < 1e-6);
        ON_3dVector t0 = n.TangentAt(n.Domain()[1]), t1 = e->TangentAt(t);
        CHECK(t0 * t1 > 0.9999);
    }
    ON_ArcCurve circle(ON_Circle(P(0, 0), 3));
    CHECK(dn::extendByLength(circle, true, 1, dn::ExtendKind::Smooth, tol, why) == nullptr);
}
