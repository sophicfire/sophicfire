// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Bend, Twist, Taper (docs/commands/bend_twist_taper.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Deform.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Geometry& geo(dn::ObjectId id) const { return *doc.find(id)->geometry; }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
double nearestVertex(const ON_Brep& b, const ON_3dPoint& p)
{
    double best = 1e300;
    for (int i = 0; i < b.m_V.Count(); ++i) best = std::min(best, b.m_V[i].point.DistanceTo(p));
    return best;
}
std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.12g", v);
    return buf;
}
std::string pt(double x, double y, double z) { return num(x) + "," + num(y) + "," + num(z); }
const double R = 20 / (ON_PI / 2);  // a spine 20 long bent through a quarter circle
}  // namespace

TEST(deform_1_line_bent_into_an_arc)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(20, 0)));
    s.doc.setSelection({id});
    const std::string through = pt(R, R, 0);
    s.type({"Bend", "0,0,0", "20,0,0", through.c_str()});
    CHECK(!s.run.active());
    const auto* c = s.curve(id);
    bool round = true;
    for (int i = 0; i <= 100; ++i) round = round && near(c->PointAt(c->Domain().ParameterAt(i / 100.0)).DistanceTo(P(0, R)), R, 0.001);
    double length = 0;
    for (int i = 1; i <= 4000; ++i)
        length += c->PointAt(c->Domain().ParameterAt(i / 4000.0)).DistanceTo(c->PointAt(c->Domain().ParameterAt((i - 1) / 4000.0)));
    CHECK(round && near(length, 20, 0.01));
    CHECK(c->PointAtEnd().DistanceTo(P(R, R)) < 1e-6 && s.saidText("control points added"));
}

TEST(deform_2_box_bent)
{
    Session s;
    s.type({"Box", "0,0", "20,2", "2"});
    const auto id = s.last();
    s.doc.setSelection({id});
    const std::string through = pt(R, 1 + R, 1);
    s.type({"Bend", "0,1,1", "20,1,1", through.c_str()});
    const auto* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && near(dn::brepVolume(*b).value, 80, 0.8));
    // The far end face turned through 90 degrees: its middle where the spine's end went.
    CHECK(nearestVertex(*b, P(R - 1, 1 + R, 0)) < 1e-6 || nearestVertex(*b, P(R + 1, 1 + R, 0)) < 1e-6);
}

TEST(deform_3_straight_and_symmetric)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto c = s.doc.add(ON_LineCurve(P(-20, 0), P(20, 0)));
    const std::string through = pt(R, R, 0);
    s.doc.setSelection({a});
    s.type({"Bend", "0,0,0", "20,0,0", through.c_str()});
    CHECK(s.curve(a)->PointAtEnd().DistanceTo(P(0, 2 * R)) < 1e-6);  // bends on: half a circle
    s.doc.setSelection({b});
    s.type({"Bend", "Straight", "0,0,0", "20,0,0", through.c_str()});
    CHECK(s.curve(b)->PointAtEnd().DistanceTo(P(R, R + 20)) < 1e-6);  // straight on past the end
    s.doc.setSelection({c});
    s.type({"Bend", "Symmetric", "0,0,0", "20,0,0", through.c_str()});
    CHECK(s.curve(c)->PointAtStart().DistanceTo(P(-R, R)) < 1e-6 && s.curve(c)->PointAtEnd().DistanceTo(P(R, R)) < 1e-6);
}

TEST(deform_4_5_twist)
{
    Session s;
    s.type({"Box", "0,0", "2,2", "10"});
    const auto a = s.last();
    s.doc.setSelection({a});
    s.type({"Twist", "1,1,0", "1,1,10", "45"});
    const auto* b = s.brep(a);
    CHECK(b->IsValid() && b->IsSolid() && near(dn::brepVolume(*b).value, 40, 0.4));
    // The top corner (0, 0) turned 45 degrees about (1, 1); the foot stays.
    CHECK(nearestVertex(*b, P(0, 0, 0)) < 1e-9 && nearestVertex(*b, P(1, 1 - std::sqrt(2.0), 10)) < 1e-6 && nearestVertex(*b, P(0, 0, 10)) > 0.5);
    // The same with two reference points 45 degrees apart.
    s.type({"Box", "0,0", "2,2", "10"});
    const auto c = s.last();
    s.doc.setSelection({c});
    const std::string second = pt(1 + std::sqrt(0.5), 1 + std::sqrt(0.5), 0);
    s.type({"Twist", "1,1,0", "1,1,10", "2,1,0", second.c_str()});
    const auto ba = s.brep(a)->BoundingBox(), bc = s.brep(c)->BoundingBox();
    CHECK(ba.m_min.DistanceTo(bc.m_min) < 1e-6 && ba.m_max.DistanceTo(bc.m_max) < 1e-6);
}

TEST(deform_6_infinite)
{
    Session s;
    const auto a = s.doc.add(ON_Point(P(2, 1, 20)));
    const auto b = s.doc.add(ON_Point(P(2, 1, 20)));
    s.doc.setSelection({a});
    s.type({"Twist", "1,1,0", "1,1,10", "90"});
    s.doc.setSelection({b});
    s.type({"Twist", "Infinite", "1,1,0", "1,1,10", "90"});
    CHECK(ON_Point::Cast(&s.geo(a))->point.DistanceTo(P(1, 2, 20)) < 1e-9);  // as at the end: 90
    CHECK(ON_Point::Cast(&s.geo(b))->point.DistanceTo(P(0, 1, 20)) < 1e-9);  // on and on: 180
}

TEST(deform_7_8_taper)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto cyl = s.last();
    s.doc.setSelection({cyl});
    s.type({"Taper", "0,0,0", "0,0,10", "5", "2"});
    const auto* b = s.brep(cyl);
    CHECK(b->IsValid() && b->IsSolid());
    CHECK(near(dn::brepVolume(*b).value, ON_PI * 10 * (25 + 10 + 4) / 3, 0.5));
    CHECK(near(b->BoundingBox().m_max.z, 10, 1e-9));
    s.type({"Box", "-5,-5", "5,5", "10"});
    const auto box = s.last();
    s.doc.setSelection({box});
    s.type({"Taper", "Flat", "0,0,0", "0,0,10", "5,0,0", "2"});
    const auto* f = s.brep(box);
    CHECK(f->IsValid() && nearestVertex(*f, P(2, 5, 10)) < 1e-6 && nearestVertex(*f, P(-2, -5, 10)) < 1e-6 && nearestVertex(*f, P(5, 5, 0)) < 1e-9);
}

TEST(deform_9_beyond_the_range_moves_whole)
{
    Session s;
    s.type({"Box", "0,0", "2,2", "10"});
    const auto a = s.last();
    s.doc.setSelection({a});
    s.type({"Twist", "1,1,0", "1,1,5", "90"});
    const auto* b = s.brep(a);
    // Above z = 5 the box is only turned: the top is still a 2 x 2 square, turned 90 degrees.
    CHECK(nearestVertex(*b, P(2, 0, 10)) < 1e-6 && nearestVertex(*b, P(0, 2, 10)) < 1e-6 && nearestVertex(*b, P(2, 2, 10)) < 1e-6);
}

TEST(deform_10_within_tolerance)
{
    const ON_LineCurve line(P(0, 0), P(20, 0));
    const dn::Morph m = dn::bendMorph(P(0, 0), P(20, 0), P(R, R), false, false);
    const dn::Deformed d = dn::deform(line, m, 0.001);
    const auto* c = ON_Curve::Cast(d.geometry.get());
    CHECK(c && d.added > 0);
    double far = 0;
    for (int i = 0; i <= 200; ++i) {
        const double t = line.Domain().ParameterAt(i / 200.0);
        far = std::max(far, m(line.PointAt(t)).DistanceTo(c->PointAt(t)));
    }
    CHECK(far <= 0.001);
    // Only moving the points: the chord, not the arc.
    const dn::Deformed rough = dn::deform(line, m, 0);
    CHECK(rough.added == 0);  // the quick look moves the points it has
}

TEST(deform_11_mesh_and_control_points)
{
    ON_Mesh mesh;
    mesh.m_V.Append(ON_3fPoint(0, 0, 0));
    mesh.m_V.Append(ON_3fPoint(2, 0, 0));
    mesh.m_V.Append(ON_3fPoint(2, 0, 10));
    mesh.m_V.Append(ON_3fPoint(0, 0, 10));
    mesh.SetQuad(0, 0, 1, 2, 3);
    const auto d = dn::deform(mesh, dn::twistMorph(P(0, 0, 0), P(0, 0, 10), ON_PI / 2, false), 0.001);
    const auto* out = ON_Mesh::Cast(d.geometry.get());
    CHECK(out && ON_3dPoint(out->Vertex(2)).DistanceTo(P(0, 2, 10)) < 1e-5 && ON_3dPoint(out->Vertex(1)).DistanceTo(P(2, 0, 0)) < 1e-6);
    Session s;
    ON_NurbsCurve c(3, false, 4, 5);
    c.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < 5; ++i) c.SetCV(i, P(1, 0, i * 2.0));
    const auto id = s.doc.add(c);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 4);
    s.type({"Twist", "0,0,0", "0,0,8", "90"});
    const auto pts = dn::controlPoints(s.geo(id));
    CHECK(pts.size() == 5 && pts[4].DistanceTo(P(0, 1, 8)) < 1e-9 && pts[2].DistanceTo(P(1, 0, 4)) < 1e-9);
}

TEST(deform_12_13_copy_undo_escape)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(20, 0)));
    s.doc.setSelection({id});
    const std::string through = pt(R, R, 0);
    s.type({"Bend", "Copy", "0,0,0", "20,0,0", through.c_str()});
    CHECK(s.doc.objects().size() == 2 && ON_LineCurve::Cast(&s.geo(id)) && s.doc.selected() == std::vector<dn::ObjectId>{s.last()});
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 1);
    s.doc.setSelection({id});
    s.type({"Bend", "0,0,0", "20,0,0"});
    const auto pv = s.run.preview(P(R, R));
    CHECK(!pv.shapes.empty());
    // The preview shows the bend: the line's preview leaves the straight line, and the spine's arc is drawn.
    double off = 0;
    for (const auto& piece : pv.shapes)
        for (const auto& p : piece) off = std::max(off, std::abs(p.y) * (p.x < R - 1 ? 1 : 0));
    CHECK(off > 1 && pv.guides.size() >= 2 && pv.guides.back().size() == 65 && pv.guides.back().back().DistanceTo(P(R, R)) < 1e-6);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && ON_LineCurve::Cast(&s.geo(id)));
}

TEST(deform_15_circles_stay_light)
{
    // A cylinder's and a sphere's weighted circles are followed with a plain spline: a few dozen points, not thousands.
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "20"});
    const auto cyl = s.last();
    s.type({"Sphere", "30,0,10", "5"});
    const auto ball = s.last();
    const dn::Morph bend = dn::bendMorph(P(0, 0, 0), P(0, 0, 20), P(10, 0, 18), false, false);
    for (auto id : {cyl, ball}) {
        const auto r = dn::deform(s.geo(id), bend, 0.001);
        const auto* b = ON_Brep::Cast(r.geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid() && !r.capped);
        if (!b) continue;
        int most = 0;
        for (int f = 0; f < b->m_F.Count(); ++f) {
            ON_NurbsSurface n;
            b->m_F[f].GetNurbForm(n);
            most = std::max(most, n.CVCount(0) * n.CVCount(1));
        }
        CHECK(most < 1000);
    }
}

TEST(deform_16_flat_faces_on_bent_parameters_mesh_right)
{
    // A box side after Bend is still flat, but its parameters follow the bend: its display mesh must cover the band it
    // is, not straight triangles across the bend.
    Session s;
    s.type({"Box", "0,0", "40,10", "10"});
    const auto id = s.last();
    s.doc.setSelection({id});
    const std::string through = pt(20, 5, 20);
    s.type({"Bend", "0,5,0", "40,5,0", through.c_str()});
    const auto* b = s.brep(id);
    std::vector<dn::MeshSource> src;
    const ON_Mesh m = dn::closedMesh(*b, dn::displaySettings(*b), nullptr, &src);
    std::vector<double> area(size_t(b->m_F.Count()), 0.0);
    for (int i = 0; i < m.FaceCount(); ++i) {
        const auto& F = m.m_F[i];
        const ON_3dPoint A(m.m_dV[F.vi[0]]), Bp(m.m_dV[F.vi[1]]), C(m.m_dV[F.vi[2]]);
        double a = 0.5 * ON_CrossProduct(Bp - A, C - A).Length();
        if (F.vi[2] != F.vi[3]) a += 0.5 * ON_CrossProduct(C - A, ON_3dPoint(m.m_dV[F.vi[3]]) - A).Length();
        area[size_t(src[size_t(F.vi[0])].face)] += a;
    }
    bool right = true;
    for (int f = 0; f < b->m_F.Count(); ++f) {
        ON_Brep* one = b->DuplicateFace(f, false);
        right = right && std::abs(area[size_t(f)] - dn::brepArea(*one).value) < 0.01 * dn::brepArea(*one).value;
        delete one;
    }
    CHECK(right);
}
