// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Crv2View, ArcBlend, ContinueCurve, OffsetNormal (docs/commands/curve_extras.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveExtras.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    template <class T> std::vector<std::pair<dn::ObjectId, const T*>> all() const
    {
        std::vector<std::pair<dn::ObjectId, const T*>> out;
        for (const auto& o : doc.objects())
            if (const auto* d = T::Cast(o.geometry.get())) out.push_back({o.id, d});
        return out;
    }
};

// The farthest a curve strays from a rule, over many of its points.
template <class F> double worst(const ON_Curve& c, F off)
{
    double w = 0;
    for (int i = 0; i <= 400; ++i) w = std::max(w, off(c.PointAt(c.Domain().ParameterAt(i / 400.0))));
    return w;
}
}  // namespace

// Row 1: a half circle of radius 10 in Top, a slanting line in Front: a curve that is the half circle seen from the
// top and the line seen from the front.
TEST(curve_extras_crv2view)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto half = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(0, 0), 10), ON_Interval(0, ON_PI))));
    const auto slant = s.doc.add(ON_LineCurve(P(-10, 0, 0), P(10, 0, 10)));
    s.run.typed("Crv2View");
    s.run.input(dn::Input::pickedCurve(half, P(0, 10)));
    s.run.input(dn::Input::pickedCurve(slant, P(0, 0, 5)));
    CHECK(!s.run.active());
    const auto made = s.doc.selected();
    CHECK(made.size() == 1);
    if (made.size() != 1) return;
    const auto* c = ON_Curve::Cast(s.doc.find(made[0])->geometry.get());
    CHECK(c != nullptr);
    if (!c) return;
    // From the top: on the half circle. From the front: on the line z = (x + 10) / 2.
    CHECK(worst(*c, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 10) + std::max(0.0, -p.y); }) < tol);
    CHECK(worst(*c, [](const ON_3dPoint& p) { return std::abs(p.z - (p.x + 10) / 2); }) < tol);
    // A fit, kept light (45 control points here), not a curve through hundreds of points.
    if (const auto* nc = ON_NurbsCurve::Cast(c)) CHECK(nc->CVCount() < 100);
    // The whole half circle is covered: from x = 10 to x = -10.
    CHECK(std::abs(std::abs(c->PointAtStart().x - c->PointAtEnd().x) - 20) < tol);

    // A front line covering only half of it: only the common part (x from 0 to 10).
    std::string why;
    auto part = dn::curveFrom2Views(*ON_Curve::Cast(s.doc.find(half)->geometry.get()), ON_3dVector::ZAxis,
                                    ON_LineCurve(P(0, 0, 0), P(20, 0, 10)), ON_3dVector::YAxis, tol, why);
    CHECK(part.size() == 1);
    if (part.size() == 1) {
        const double x0 = std::min(part[0]->PointAtStart().x, part[0]->PointAtEnd().x);
        const double x1 = std::max(part[0]->PointAtStart().x, part[0]->PointAtEnd().x);
        CHECK(std::abs(x0) < tol && std::abs(x1 - 10) < tol);
        CHECK(worst(*part[0], [](const ON_3dPoint& p) { return std::abs(p.z - p.x / 2); }) < tol);
    }
    // Two curves drawn in the same view: refused.
    const auto flat = s.doc.add(ON_LineCurve(P(-10, -5), P(10, -2)));
    s.run.typed("Crv2View");
    s.run.input(dn::Input::pickedCurve(half, P(0, 10)));
    s.run.input(dn::Input::pickedCurve(flat, P(0, -3.5)));
    CHECK(!s.run.active() && s.said.find("same way") != std::string::npos);
}

// Row 2: two parallel lines, one shifted: two arcs, tangent at both ends and where they meet (G1), each of one
// curvature.
TEST(curve_extras_arcblend)
{
    Session s;
    const auto l1 = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto l2 = s.doc.add(ON_LineCurve(P(20, 5), P(30, 5)));
    s.run.typed("ArcBlend");
    s.run.input(dn::Input::pickedCurve(l1, P(9, 0)));
    s.run.input(dn::Input::pickedCurve(l2, P(21, 5)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto pcs = s.all<ON_PolyCurve>();
    CHECK(pcs.size() == 1);
    if (pcs.size() != 1) return;
    const ON_PolyCurve& b = *pcs[0].second;
    CHECK(b.Count() == 2);
    bool arcs = b.Count() == 2;
    for (int i = 0; i < b.Count(); ++i) {
        ON_Arc a;
        arcs = arcs && b.SegmentCurve(i)->IsArc(nullptr, &a, 1e-9);
    }
    CHECK(arcs);
    if (b.Count() != 2) return;
    const ON_Curve& a1 = *b.SegmentCurve(0);
    const ON_Curve& a2 = *b.SegmentCurve(1);
    CHECK(a1.PointAtStart().DistanceTo(P(10, 0)) < 1e-9 && a2.PointAtEnd().DistanceTo(P(20, 5)) < 1e-9);
    // Tangent to the lines at both ends and to each other where they meet.
    CHECK((a1.TangentAt(a1.Domain().Min()) - ON_3dVector(1, 0, 0)).Length() < 1e-9);
    CHECK((a2.TangentAt(a2.Domain().Max()) - ON_3dVector(1, 0, 0)).Length() < 1e-9);
    CHECK((a1.TangentAt(a1.Domain().Max()) - a2.TangentAt(a2.Domain().Min())).Length() < 1e-9);
    // Ratio 1: the two arcs alike (here the same length).
    CHECK(std::abs(dn::arcLength(a1, a1.Domain().Min(), a1.Domain().Max()) - dn::arcLength(a2, a2.Domain().Min(), a2.Domain().Max())) < 1e-9);
    // Curvature the same all along each arc.
    for (const ON_Curve* seg : {&a1, &a2}) {
        double kmin = 1e9, kmax = 0;
        for (int i = 0; i <= 20; ++i) {
            const double k = seg->CurvatureAt(seg->Domain().ParameterAt(i / 20.0)).Length();
            kmin = std::min(kmin, k), kmax = std::max(kmax, k);
        }
        CHECK(kmax - kmin < 1e-9);
    }
    // Another ratio: still tangent everywhere, the join moved.
    const dn::CurveEnd e1 = dn::curveEndNear(ON_LineCurve(P(0, 0), P(10, 0)), P(9, 0));
    const dn::CurveEnd e2 = dn::curveEndNear(ON_LineCurve(P(20, 5), P(30, 5)), P(21, 5));
    const auto r2 = dn::arcBlend(e1, e2, 2.0);
    CHECK(r2.curve && r2.join.DistanceTo(P(15, 2.5)) > 0.1);
    if (r2.curve) {
        const ON_Curve& s1 = *r2.curve->SegmentCurve(0);
        const ON_Curve& s2 = *r2.curve->SegmentCurve(1);
        CHECK((s1.TangentAt(s1.Domain().Max()) - s2.TangentAt(s2.Domain().Min())).Length() < 1e-9);
        CHECK((s2.TangentAt(s2.Domain().Max()) - ON_3dVector(1, 0, 0)).Length() < 1e-9);
    }
    // Dragging finds the ratio whose join is under the cursor.
    CHECK(std::abs(dn::arcBlendRatioNear(e1, e2, r2.join) - 2.0) < 1e-3);
    // Join: one curve from the first line through the arcs into the second.
    s.run.typed("ArcBlend");
    s.run.input(dn::Input::pickedCurve(l1, P(9, 0)));
    s.run.input(dn::Input::pickedCurve(l2, P(21, 5)));
    s.run.typed("Join");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.find(l2) == nullptr);
    const dn::Object* joined = s.doc.find(l1);
    const auto* jc = joined ? ON_Curve::Cast(joined->geometry.get()) : nullptr;
    CHECK(jc && jc->PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && jc->PointAtEnd().DistanceTo(P(30, 5)) < 1e-9);
    if (jc) CHECK(std::abs(dn::arcLength(*jc, jc->Domain().Min(), jc->Domain().Max()) - 20 - 2 * dn::arcLength(a1, a1.Domain().Min(), a1.Domain().Max())) < 1e-6);
    s.run.typed("Undo");
    CHECK(s.doc.find(l2) != nullptr && ON_LineCurve::Cast(s.doc.find(l1)->geometry.get()));
}

// Row 3: three control points added: three more, the ones there unchanged, the degree the same.
TEST(curve_extras_continue_curve)
{
    Session s;
    ON_3dPointArray cv;
    for (const auto& p : {P(0, 0), P(5, 5), P(10, 0), P(15, 5), P(20, 0)}) cv.Append(p);
    ON_NurbsCurve n;
    n.CreateClampedUniformNurbs(3, 4, cv.Count(), cv.Array());
    const auto id = s.doc.add(n);
    s.run.typed("ContinueCurve");
    s.run.input(dn::Input::pickedCurve(id, P(19, 0.5)));
    for (const char* t : {"25,5,0", "30,0,0", "35,5,0"}) s.run.typed(t);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto* c = ON_NurbsCurve::Cast(s.doc.find(id)->geometry.get());
    CHECK(c && c->CVCount() == 8 && c->Degree() == 3);
    if (c && c->CVCount() == 8) {
        bool same = true;
        for (int i = 0; i < 5; ++i) {
            ON_3dPoint q;
            c->GetCV(i, q);
            same = same && q.DistanceTo(cv[i]) < 1e-12;
        }
        CHECK(same);
        CHECK(c->PointAtEnd().DistanceTo(P(35, 5)) < 1e-12 && c->PointAtStart().DistanceTo(P(0, 0)) < 1e-12);
    }
    // At the start: the new points come first, going out.
    auto atStart = dn::continueCurve(n, false, {P(-5, 5), P(-10, 0)});
    CHECK(atStart && atStart->CVCount() == 7 && atStart->Degree() == 3);
    if (atStart && atStart->CVCount() == 7) {
        ON_3dPoint q;
        atStart->GetCV(0, q);
        CHECK(q.DistanceTo(P(-10, 0)) < 1e-12);
        bool same = true;
        for (int i = 0; i < 5; ++i) {
            atStart->GetCV(i + 2, q);
            same = same && q.DistanceTo(cv[i]) < 1e-12;
        }
        CHECK(same);
    }
    // A degree 2 curve stays degree 2; a closed one is refused.
    ON_NurbsCurve quad;
    quad.CreateClampedUniformNurbs(3, 3, 4, cv.Array());
    auto q2 = dn::continueCurve(quad, true, {P(30, 0)});
    CHECK(q2 && q2->Degree() == 2 && q2->CVCount() == 5);
    CHECK(!dn::continueCurve(ON_ArcCurve(ON_Circle(P(0, 0), 5)), true, {P(10, 0)}));
    s.run.typed("Undo");
    CHECK(ON_NurbsCurve::Cast(s.doc.find(id)->geometry.get())->CVCount() == 5);
}

// Rows 4 and 5: a line up a cylinder of radius 10, moved 2 along the normals: 12 from the axis; Loft=Yes adds the
// ruled surface between them.
TEST(curve_extras_offset_normal)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const ON_Cylinder cyl(ON_Circle(ON_xy_plane, 10), 20);
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, false, false));
    CHECK(b != nullptr);
    if (!b) return;
    const auto srf = s.doc.add(*b);
    const auto line = s.doc.add(ON_LineCurve(P(0, 10, 2), P(0, 10, 18)));
    s.run.typed("OffsetNormal");
    s.run.input(dn::Input::pickedCurve(line, P(0, 10, 10)));
    s.run.input(dn::Input::pickedFace(srf, 0, P(0, 10, 10)));
    s.run.typed("2");
    CHECK(!s.run.active());
    auto made = s.doc.selected();
    CHECK(made.size() == 1);
    if (made.size() == 1) {
        const auto* c = ON_Curve::Cast(s.doc.find(made[0])->geometry.get());
        CHECK(c && worst(*c, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 12); }) < tol);
        CHECK(c && c->PointAtStart().DistanceTo(P(0, 12, 2)) < tol && c->PointAtEnd().DistanceTo(P(0, 12, 18)) < tol);
    }
    // A curve round the cylinder, Loft=Yes: the new curve 12 out, and a ruled surface between.
    const auto ring = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane(P(0, 0, 5), ON_3dVector::ZAxis), 10), ON_Interval(0, ON_PI))));
    const size_t breps = s.all<ON_Brep>().size();
    s.run.typed("OffsetNormal");
    s.run.input(dn::Input::pickedCurve(ring, P(10, 0, 5)));
    s.run.input(dn::Input::pickedFace(srf, 0, P(10, 0, 5)));
    s.run.typed("Loft");
    s.run.input(dn::Input::enter());  // the distance as it was: 2
    CHECK(!s.run.active() && s.all<ON_Brep>().size() == breps + 1);
    made = s.doc.selected();
    CHECK(made.size() == 2);
    for (dn::ObjectId id : made)
        if (const auto* c = ON_Curve::Cast(s.doc.find(id)->geometry.get()))
            CHECK(worst(*c, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 12) + std::abs(p.z - 5); }) < tol);
    s.run.typed("Undo");  // one step: both go
    CHECK(s.all<ON_Brep>().size() == breps);
}
