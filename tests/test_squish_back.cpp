// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SquishBack (docs/commands/squish_back.md, section 5).
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/File3dm.h"
#include "core/SoftEdit.h"
#include "core/SplitBrep.h"
#include "core/Squish.h"
#include "core/SquishBack.h"
#include "core/SurfaceTools.h"
#include "core/Unroll.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> cap(double r, double from, double to)
{
    const ON_Arc a(ON_Circle(ON_Plane(P(0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), r), ON_Interval(from, to));
    auto* s = new ON_RevSurface();
    s->m_curve = new ON_ArcCurve(a);
    s->m_axis = ON_Line(P(0, 0), P(0, 0, 1));
    s->m_angle = ON_Interval(0, 2 * ON_PI);
    s->m_t = s->m_angle;
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    b->Create(srf);
    return b;
}

ON_BoundingBox box(const ON_Geometry& g) { return g.BoundingBox(); }

ON_3dPoint at(const ON_BoundingBox& bb, double x, double y)
{
    return P(bb.m_min.x + x * (bb.m_max.x - bb.m_min.x), bb.m_min.y + y * (bb.m_max.y - bb.m_min.y));
}

// The most a curve's points (200 of them) are away from the sphere of radius r round the origin.
double offSphere(const ON_Curve& c, double r)
{
    double worst = 0;
    for (int i = 0; i <= 200; ++i) worst = std::max(worst, std::abs(c.PointAt(c.Domain().ParameterAt(i / 200.0)).DistanceTo(P(0, 0)) - r));
    return worst;
}

// How far p is from the mesh (its quads split in two triangles), sampled finely on each.
double offMesh(const ON_Mesh& m, const ON_3dPoint& p)
{
    double best = ON_DBL_MAX;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        for (int k = 0; k < (F.IsQuad() ? 2 : 1); ++k) {
            const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[k == 0 ? 1 : 2]), c = m.Vertex(F.vi[k == 0 ? 2 : 3]);
            ON_3dVector n = ON_CrossProduct(b - a, c - a);
            n.Unitize();
            const ON_3dPoint q = p - ((p - a) * n) * n;  // in the triangle's plane
            const ON_3dVector v0 = b - a, v1 = c - a, v2 = q - a;
            const double d00 = v0 * v0, d01 = v0 * v1, d11 = v1 * v1, d20 = v2 * v0, d21 = v2 * v1, den = d00 * d11 - d01 * d01;
            const double y = (d11 * d20 - d01 * d21) / den, z = (d00 * d21 - d01 * d20) / den;
            if (y >= -1e-9 && z >= -1e-9 && y + z <= 1 + 1e-9) best = std::min(best, std::abs((p - a) * n));
        }
    }
    return best;
}

double offSurface(const ON_Curve& c, const ON_Surface& s)
{
    double worst = 0;
    for (int i = 0; i <= 200; ++i) {
        double u = 0, v = 0;
        worst = std::max(worst, dn::nearestOnSurface(s, c.PointAt(c.Domain().ParameterAt(i / 200.0)), u, v));
    }
    return worst;
}

}  // namespace

TEST(squish_back_1_3_cylinder_sphere_points)
{
    const double tol = 0.001;
    // 1: a slanted line on the squished cylinder goes back as a helix: on the cylinder, as long as it was.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false));
    dn::SquishResult c = dn::squishBrep(*cyl, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(c.faces.size() == 1);
    if (c.faces.size() == 1) {
        CHECK(dn::squishedState(*c.faces[0]) == dn::SquishedState::Ok);
        const ON_BoundingBox bb = box(*c.faces[0]);
        ON_LineCurve line(at(bb, 0.1, 0.1), at(bb, 0.9, 0.8));
        dn::SquishBackResult r = dn::squishBack({c.faces[0].get()}, {&line}, {}, tol);
        CHECK(r.curves.size() == 1 && r.curvesCut == 0 && r.curvesSkipped == 0);
        if (r.curves.size() == 1) {
            double worst = 0;
            for (int i = 0; i <= 200; ++i) {
                const ON_3dPoint q = r.curves[0]->PointAt(r.curves[0]->Domain().ParameterAt(i / 200.0));
                worst = std::max(worst, std::abs(std::hypot(q.x, q.y) - 10));
            }
            CHECK(worst < tol);
            CHECK(std::abs(dn::curveLength(*r.curves[0]) / line.m_line.Length() - 1) < 1e-4);
        }
    }
    // 2: a circle on the squished half sphere goes back closed, on the sphere.
    auto half = cap(10, 0, ON_PI / 2);
    dn::SquishResult h = dn::squishBrep(*half, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(h.faces.size() == 1);
    if (h.faces.size() == 1) {
        const ON_BoundingBox bb = box(*h.faces[0]);
        // (The flat half sphere is a heart: the seam cut open is a notch from the top edge down to the pole in the
        // middle; the circle and points are in the lower half.)
        ON_ArcCurve circle(ON_Circle(ON_Plane(at(bb, 0.5, 0.25), ON_3dVector::ZAxis), 0.15 * (bb.m_max.y - bb.m_min.y)));
        // 3: points: where their (u, v) on the flat face is on the sphere.
        const std::vector<ON_3dPoint> pts{at(bb, 0.3, 0.4), at(bb, 0.6, 0.3), at(bb, 0.5, 0.2)};
        dn::SquishBackResult r = dn::squishBack({h.faces[0].get()}, {&circle}, pts, tol);
        CHECK(r.curves.size() == 1 && r.points.size() == 3);
        if (r.curves.size() == 1) CHECK(r.curves[0]->IsClosed() && offSphere(*r.curves[0], 10) < 1.5 * tol);
        const ON_Surface* flat = h.faces[0]->m_F[0].SurfaceOf();
        for (size_t k = 0; k < r.points.size(); ++k) {
            double u = 0, v = 0;
            dn::nearestOnSurface(*flat, pts[k], u, v);
            CHECK(r.points[k].DistanceTo(half->m_F[0].SurfaceOf()->PointAt(u, v)) < 1e-6);
        }
    }
}

TEST(squish_back_torus_followed_where_pressed_hard)
{
    // A torus: the inner side pressed into a small part of the flat shape; a wave across it still goes back onto the
    // torus all the way (followed point by point, no shortcut through the tube).
    const double tol = 0.001;
    ON_Brep torus;
    ON_Surface* ts = ON_Torus(ON_Plane::World_xy, 10, 3).RevSurfaceForm();
    torus.Create(ts);
    dn::SquishResult r = dn::squishBrep(torus, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(r.faces.size() == 1);
    if (r.faces.size() != 1) return;
    const ON_BoundingBox bb = box(*r.faces[0]);
    for (double y : {0.3, 0.45, 0.6}) {
        ON_3dPointArray pts;
        for (int i = 0; i <= 40; ++i) {
            const double t = i / 40.0;
            pts.Append(at(bb, 0.1 + 0.8 * t, y + 0.1 * std::sin(6 * t)));
        }
        ON_PolylineCurve wave(pts);
        dn::SquishBackResult b = dn::squishBack({r.faces[0].get()}, {&wave}, {}, tol);
        CHECK(!b.curves.empty());
        for (const auto& k : b.curves) {
            double worst = 0;
            for (int i = 0; i <= 1000; ++i) {
                const ON_3dPoint q = k->PointAt(k->Domain().ParameterAt(i / 1000.0));
                worst = std::max(worst, std::abs(std::hypot(std::hypot(q.x, q.y) - 10, q.z) - 3));
            }
            CHECK(worst < tol);
        }
    }
}

TEST(squish_back_4_8_round_trip_moved_saved_cut_two_faces)
{
    const double tol = 0.001;
    auto shallow = cap(50, ON_PI / 2 - ON_PI / 12, ON_PI / 2);
    const ON_Surface* s = shallow->m_F[0].SurfaceOf();
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    // 4: a curve taken along by Squish, squished back: where it was.
    std::vector<ON_3dPoint> line;
    for (int i = 0; i <= 30; ++i) line.push_back(s->PointAt(du.ParameterAt(0.1 + 0.6 * i / 30.0), dv.ParameterAt(0.5)));
    const auto curve = dn::curveThroughPoints(line, 3, false);
    dn::SquishResult along = dn::squishBrep(*shallow, {curve.get()}, {}, dn::SquishMode::Squish, tol);
    CHECK(along.faces.size() == 1 && along.curves.size() == 1);
    if (along.faces.size() != 1 || along.curves.size() != 1) return;
    const ON_Brep& flat = *along.faces[0];
    dn::SquishBackResult back = dn::squishBack({&flat}, {along.curves[0].get()}, {}, tol);
    CHECK(back.curves.size() == 1);
    if (back.curves.size() == 1) {
        double worst = 0;
        for (int i = 0; i <= 100; ++i) {
            const ON_3dPoint q = curve->PointAt(curve->Domain().ParameterAt(i / 100.0));
            worst = std::max(worst, q.DistanceTo(back.curves[0]->PointAt(dn::closestParameter(*back.curves[0], q))));
        }
        CHECK(worst < 10 * tol);
    }
    // 5: the flat one moved, turned and scaled (and the curve with it): the same.
    ON_Xform turn;
    turn.Rotation(ON_PI / 2, ON_3dVector::ZAxis, P(0, 0));
    ON_Xform xf = ON_Xform::TranslationTransformation(100, -30, 7) * turn * ON_Xform::ScaleTransformation(P(0, 0), 2);
    ON_Brep moved(flat);
    moved.Transform(xf);
    std::unique_ptr<ON_Curve> movedCurve(along.curves[0]->DuplicateCurve());
    movedCurve->Transform(xf);
    CHECK(dn::squishedState(moved) == dn::SquishedState::Ok);
    dn::SquishBackResult back2 = dn::squishBack({&moved}, {movedCurve.get()}, {}, tol);
    CHECK(back2.curves.size() == 1);
    if (back.curves.size() == 1 && back2.curves.size() == 1)
        CHECK(back.curves[0]->PointAt(back.curves[0]->Domain().Mid()).DistanceTo(back2.curves[0]->PointAt(back2.curves[0]->Domain().Mid())) < tol);
    // 6: saved and opened again (the original not in the file): still squishes back, to the same place.
    {
        dn::Document doc;
        doc.add(flat);
        const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_squish_back.3dm").string();
        CHECK(dn::write3dm(doc, path));
        dn::Document reopened;
        CHECK(dn::read3dm(reopened, path));
        const ON_Geometry* g = reopened.objects().empty() ? nullptr : reopened.objects()[0].geometry.get();
        CHECK(g && dn::squishedState(*g) == dn::SquishedState::Ok);
        if (g) {
            dn::SquishBackResult b3 = dn::squishBack({g}, {along.curves[0].get()}, {}, tol);
            CHECK(b3.curves.size() == 1);
            if (b3.curves.size() == 1 && back.curves.size() == 1)
                CHECK(b3.curves[0]->PointAtStart().DistanceTo(back.curves[0]->PointAtStart()) < 1e-9);
        }
        std::filesystem::remove(path);
    }
    // 7: a line half off the flat face: only the part on it; one wholly off: left out.
    const ON_BoundingBox bb = box(flat);
    ON_LineCurve half(at(bb, 0.5, 0.5), at(bb, 1.5, 0.5)), off(at(bb, 1.2, 0.2), at(bb, 1.6, 0.8));
    dn::SquishBackResult cut = dn::squishBack({&flat}, {&half, &off}, {P(1e4, 0)}, tol);
    CHECK(cut.curves.size() == 1 && cut.curvesCut == 1 && cut.curvesSkipped == 1 && cut.pointsSkipped == 1);
    if (cut.curves.size() == 1) {
        CHECK(offSphere(*cut.curves[0], 50) < 1.5 * tol);
        // It ends on the face's edge: the rim of the cap.
        CHECK(std::abs(cut.curves[0]->PointAtEnd().z - 50 * std::cos(ON_PI / 12)) < 10 * tol);
    }
    // 8: two faces (a cap with a round piece cut out), a line across both flat ones: a curve on each, cut between.
    ON_3dPointArray a2, a3;
    for (int i = 0; i <= 48; ++i) {
        const double u = du.ParameterAt(0.5 + 0.06 * std::cos(2 * ON_PI * i / 48)), v = dv.ParameterAt(0.4 + 0.15 * std::sin(2 * ON_PI * i / 48));
        a2.Append(P(u, v)), a3.Append(s->PointAt(u, v));
    }
    ON_PolylineCurve uv(a2), c3(a3);
    dn::SplitResult two = dn::splitFaces(*shallow, {dn::FaceCurve{0, &uv, &c3}}, tol);
    CHECK(two.brep && two.brep->m_F.Count() == 2);
    if (two.brep) {
        dn::SquishResult sq = dn::squishBrep(*two.brep, {}, {}, dn::SquishMode::Squish, tol);
        CHECK(sq.faces.size() == 2);
        if (sq.faces.size() == 2) {
            ON_LineCurve across(box(*sq.faces[0]).Center(), box(*sq.faces[1]).Center());
            dn::SquishBackResult r = dn::squishBack({sq.faces[0].get(), sq.faces[1].get()}, {&across}, {}, tol);
            CHECK(r.curves.size() == 2 && r.curvesCut == 1);
            for (const auto& k : r.curves) CHECK(offSphere(*k, 50) < 1.5 * tol);
        }
    }
}

TEST(squish_back_9_11_mesh_changed_unrolled)
{
    const double tol = 0.001;
    // 9: a mesh: the line and point go back onto the mesh.
    ON_Mesh m;
    const int n = 20;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) {
            const double x = -5 + 10.0 * i / n, y = -5 + 10.0 * j / n;
            m.SetVertex(i * (n + 1) + j, P(x, y, std::sqrt(100 - x * x - y * y)));
        }
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) m.SetQuad(i * n + j, i * (n + 1) + j, (i + 1) * (n + 1) + j, (i + 1) * (n + 1) + j + 1, i * (n + 1) + j + 1);
    dn::SquishResult mr = dn::squishMesh(m, tol);
    CHECK(mr.mesh && dn::squishedState(*mr.mesh) == dn::SquishedState::Ok);
    if (mr.mesh) {
        const ON_BoundingBox bb = box(*mr.mesh);
        ON_LineCurve line(at(bb, 0.2, 0.3), at(bb, 0.8, 0.6));
        dn::SquishBackResult r = dn::squishBack({mr.mesh.get()}, {&line}, {at(bb, 0.4, 0.5)}, tol);
        CHECK(r.curves.size() == 1 && r.points.size() == 1);
        double worst = 0;
        if (r.curves.size() == 1)
            for (int i = 0; i <= 100; ++i) worst = std::max(worst, offMesh(m, r.curves[0]->PointAt(r.curves[0]->Domain().ParameterAt(i / 100.0))));
        if (r.points.size() == 1) worst = std::max(worst, offMesh(m, r.points[0]));
        CHECK(worst < tol);
    }
    // 10: a plain plane is not squished; a squished one whose control point was moved is changed.
    ON_Brep plane;
    ON_Surface* ps = new ON_PlaneSurface(ON_Plane::World_xy);
    static_cast<ON_PlaneSurface*>(ps)->SetExtents(0, ON_Interval(0, 10));
    static_cast<ON_PlaneSurface*>(ps)->SetExtents(1, ON_Interval(0, 10));
    plane.Create(ps);
    CHECK(dn::squishedState(plane) == dn::SquishedState::None);
    auto shallow = cap(50, ON_PI / 2 - ON_PI / 12, ON_PI / 2);
    dn::SquishResult sq = dn::squishBrep(*shallow, {}, {}, dn::SquishMode::Squish, tol);
    if (sq.faces.size() == 1) {
        ON_Brep edited(*sq.faces[0]);
        if (auto* ns = ON_NurbsSurface::Cast(edited.m_S[edited.m_F[0].m_si])) {
            ON_3dPoint cv;
            ns->GetCV(ns->CVCount(0) / 2, ns->CVCount(1) / 2, cv);
            ns->SetCV(ns->CVCount(0) / 2, ns->CVCount(1) / 2, cv + ON_3dVector(0, 0, 1));
        }
        CHECK(dn::squishedState(edited) == dn::SquishedState::Changed);
        // Smash keeps its original too.
        dn::SquishResult sm = dn::squishBrep(*shallow, {}, {}, dn::SquishMode::Smash, tol);
        CHECK(sm.faces.size() == 1 && dn::squishedState(*sm.faces[0]) == dn::SquishedState::Ok);
    }
    // 11: UnrollSrf: a line on an unrolled cone goes back onto the cone; joined pieces keep every face's original.
    std::unique_ptr<ON_Brep> cone(ON_BrepCone(ON_Cone(ON_Plane(P(0, 0, 10), ON_3dVector::ZAxis), -10, 5), false));
    CHECK(cone != nullptr);
    if (cone) {
        dn::UnrollResult u = dn::unrollFace(*cone, 0, tol);
        CHECK(u.brep && dn::squishedState(*u.brep) == dn::SquishedState::Ok);
        if (u.brep) {
            const ON_BoundingBox bb = box(*u.brep);
            ON_3dPoint a = at(bb, 0.5, 0.2), b = at(bb, 0.5, 0.25);
            ON_LineCurve probe(a, b);
            dn::SquishBackResult r = dn::squishBack({u.brep.get()}, {&probe}, {}, tol);
            CHECK(r.curves.size() == 1);
            if (r.curves.size() == 1) CHECK(offSurface(*r.curves[0], *cone->m_F[0].SurfaceOf()) < tol);
        }
    }
    std::unique_ptr<ON_Brep> b(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0), P(4, 0), P(4, 3), P(0, 3), P(0, 0, 2), P(4, 0, 2), P(4, 3, 2), P(0, 3, 2)}.data()));
    dn::UnrollAllResult all = dn::unrollBrep(*b, {}, false, tol);
    CHECK(!all.pieces.empty());
    for (const auto& p : all.pieces) {
        CHECK(dn::squishedState(*p) == dn::SquishedState::Ok);
        // Each face of the piece: a point in the middle of it goes back onto the box.
        for (int f = 0; f < p->m_F.Count(); ++f) {
            const ON_Surface* fs = p->m_F[f].SurfaceOf();
            const ON_3dPoint mid = fs->PointAt(fs->Domain(0).Mid(), fs->Domain(1).Mid());
            dn::SquishBackResult r = dn::squishBack({p.get()}, {}, {mid}, tol);
            CHECK(r.points.size() == 1);
            if (r.points.size() == 1) {
                const ON_3dPoint q = r.points[0];
                const bool onBox = std::abs(q.x) < 1e-6 || std::abs(q.x - 4) < 1e-6 || std::abs(q.y) < 1e-6 || std::abs(q.y - 3) < 1e-6 ||
                                   std::abs(q.z) < 1e-6 || std::abs(q.z - 2) < 1e-6;
                CHECK(onBox);
            }
        }
    }
}

TEST(squish_back_12_13_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto c = doc.add(*cap(50, ON_PI / 2 - ON_PI / 12, ON_PI / 2));
    doc.setSelection({c});
    run.typed("Squish");
    run.input(dn::Input::enter());  // nothing to take along
    CHECK(doc.objects().size() == 2);
    const dn::ObjectId flat = doc.objects().back().id;
    const ON_BoundingBox bb = doc.find(flat)->geometry->BoundingBox();
    const auto line = doc.add(ON_LineCurve(at(bb, 0.2, 0.3), at(bb, 0.8, 0.6)));
    const auto pt = doc.add(ON_Point(at(bb, 0.5, 0.5)));
    // The flat one, Enter, the line and point, Enter.
    doc.clearSelection();
    run.typed("SquishBack");
    doc.setSelection({flat});
    run.input(dn::Input::enter());
    doc.setSelection({line, pt});
    run.input(dn::Input::enter());
    CHECK(said.find("Squished back 1 curve and 1 point.") != std::string::npos);
    CHECK(doc.objects().size() == 6);
    run.typed("Undo");
    CHECK(doc.objects().size() == 4);
    // Escape: nothing.
    run.typed("SquishBack");
    doc.setSelection({flat});
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 4);
    // 13: all chosen beforehand: done at once.
    doc.setSelection({flat, line});
    run.typed("SquishBack");
    CHECK(doc.objects().size() == 5);
    run.typed("Undo");
    // Not a squished surface: said.
    said.clear();
    doc.setSelection({c});
    run.typed("SquishBack");
    run.input(dn::Input::enter());
    CHECK(said.find("not a squished surface") != std::string::npos);
}
