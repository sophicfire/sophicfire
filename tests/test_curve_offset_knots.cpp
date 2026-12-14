// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetMultiple, RibbonOffset, CSec, RemoveMultiKnot, RebuildCrvNonUniform, InsertLineIntoCrv, FitCurveToSurface
// (docs/commands/curve_offset_knots_more.md, section 5).
#include <algorithm>
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveOffsetKnots.h"
#include "core/Document.h"
#include "core/Measure.h"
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
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
};

template <class F> double worst(const ON_Curve& c, F off, int n = 400)
{
    double w = 0;
    for (int i = 0; i <= n; ++i) w = std::max(w, off(c.PointAt(c.Domain().ParameterAt(double(i) / n))));
    return w;
}

double radiusSpread(const ON_Curve& c, double r)
{
    return worst(c, [r](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - r) + std::abs(p.z); });
}

double angleBetween(ON_3dVector a, ON_3dVector b)
{
    a.Unitize(), b.Unitize();
    return std::acos(std::clamp(a * b, -1.0, 1.0));
}
}  // namespace

// Row 1: a circle of radius 10 offset outwards, Distance 1, Count 3: circles of radius 11, 12 and 13.
TEST(curve_offset_multiple_circle)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
    s.run.typed("OffsetMultiple");
    s.run.input(dn::Input::pickedCurve(circle, P(10, 0)));
    s.run.input(dn::Input::typed("Distance=1"));
    s.run.input(dn::Input::typed("Count=3"));
    s.run.input(dn::Input::picked(P(20, 0)));
    CHECK(!s.run.active());
    auto out = s.made<ON_Curve>();
    CHECK(out.size() == 3);
    std::vector<double> radii;
    for (const auto* c : out) {
        const double r = std::hypot(c->PointAtStart().x, c->PointAtStart().y);
        radii.push_back(std::round(r));
        CHECK(radiusSpread(*c, std::round(r)) < tol);
        CHECK(c->IsClosed());
    }
    std::sort(radii.begin(), radii.end());
    CHECK(radii == std::vector<double>({11, 12, 13}));

    // A small circle inwards: it stops at the step it cannot make, and says so.
    const auto small = s.doc.add(ON_ArcCurve(ON_Circle(P(50, 0), 2.5)));
    s.doc.clearSelection();
    s.run.typed("OffsetMultiple");
    s.run.input(dn::Input::pickedCurve(small, P(52.5, 0)));
    s.run.input(dn::Input::picked(P(50, 0.5)));  // Distance 1, Count 3 remembered from last time
    CHECK(!s.run.active());
    CHECK(s.made<ON_Curve>().size() == 2);
    CHECK(s.said.find("stopped after 2 of 3") != std::string::npos);

    // Side=Both: three on each side.
    const auto line = s.doc.add(ON_LineCurve(P(0, 40), P(10, 40)));
    s.doc.clearSelection();
    s.run.typed("OffsetMultiple");
    s.run.input(dn::Input::pickedCurve(line, P(5, 40)));
    s.run.input(dn::Input::typed("Side"));
    s.run.input(dn::Input::picked(P(5, 41)));
    CHECK(s.made<ON_Curve>().size() == 6);
    // Remembered when the command finishes, not when it is cancelled.
    s.doc.clearSelection();
    s.run.typed("OffsetMultiple");
    s.run.input(dn::Input::pickedCurve(line, P(5, 40)));
    CHECK(s.run.promptLine().find("Side=Both") != std::string::npos);
    s.run.input(dn::Input::typed("Side"));
    s.run.input(dn::Input::escape());
    s.run.typed("OffsetMultiple");
    s.run.input(dn::Input::pickedCurve(line, P(5, 40)));
    CHECK(s.run.promptLine().find("Side=Both") != std::string::npos);
    s.run.input(dn::Input::escape());
}

// Row 2: a line of length 10, RibbonOffset Distance 2: the offset line, two lines joining the ends, a flat 10 x 2 surface.
TEST(curve_ribbon_offset_line)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.run.typed("RibbonOffset");
    s.run.input(dn::Input::pickedCurve(line, P(5, 0)));
    s.run.input(dn::Input::typed("Distance"));
    s.run.input(dn::Input::typed("2"));
    s.run.input(dn::Input::picked(P(5, 3)));
    CHECK(!s.run.active());
    const auto curves = s.made<ON_Curve>();
    const auto breps = s.made<ON_Brep>();
    CHECK(curves.size() == 3);
    CHECK(breps.size() == 1);
    int offsets = 0, connectors = 0;
    for (const auto* c : curves) {
        const double len = c->PointAtStart().DistanceTo(c->PointAtEnd());
        if (std::abs(len - 10) < tol && std::abs(c->PointAtStart().y - 2) < tol && std::abs(c->PointAtEnd().y - 2) < tol) ++offsets;
        if (std::abs(len - 2) < tol && std::abs(c->PointAtStart().x - c->PointAtEnd().x) < tol) ++connectors;
    }
    CHECK(offsets == 1 && connectors == 2);
    if (breps.size() == 1) {
        CHECK(std::abs(dn::brepArea(*breps[0]).value - 20) < 1e-6);
        ON_BoundingBox bb = breps[0]->BoundingBox();
        CHECK(std::abs(bb.m_max.z - bb.m_min.z) < tol);  // flat
        CHECK(std::abs(bb.m_max.x - bb.m_min.x - 10) < tol && std::abs(bb.m_max.y - bb.m_min.y - 2) < tol);
    }
}

// Row 3: three parallel arcs, CSec with a line across them: one section curve through the three crossings.
TEST(curve_csec_three_arcs)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    std::vector<dn::ObjectId> rails;
    for (double z : {0.0, 5.0, 10.0}) {
        ON_Arc arc(ON_Circle(ON_Plane(P(0, 0, z), ON_3dVector::ZAxis), 10 + z * 0.3), ON_Interval(0, ON_PI));
        rails.push_back(s.doc.add(ON_ArcCurve(arc)));
    }
    s.run.typed("CSec");
    for (auto r : rails) s.run.input(dn::Input::pickedCurve(r, s.curve(r)->PointAtStart()));
    s.run.input(dn::Input::enter());
    // A line in Top across the arcs at x = 3 (the view looks down Z, so the cut is the plane x = 3).
    s.run.input(dn::Input::picked(P(3, -1)));
    s.run.input(dn::Input::picked(P(3, 20)));
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto out = s.made<ON_Curve>();
    CHECK(out.size() == 1);
    if (out.size() != 1) return;
    for (auto r : rails) {
        const ON_Curve* rail = s.curve(r);
        const auto hits = dn::curvePlaneHits(*rail, ON_Plane(P(3, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis), tol);
        CHECK(hits.size() == 1);
        if (hits.empty()) continue;
        const ON_3dPoint h = rail->PointAt(hits[0]);
        CHECK(std::abs(h.x - 3) < tol);
        CHECK(h.DistanceTo(out[0]->PointAt(dn::closestParameter(*out[0], h))) < tol);
    }
    // Smooth (a cubic) and lying in the cut plane.
    if (const auto* n = ON_NurbsCurve::Cast(out[0])) CHECK(n->Degree() == 3);
    CHECK(worst(*out[0], [](const ON_3dPoint& p) { return std::abs(p.x - 3); }) < tol);

    // A line that misses the third rail: no section, and the rail is named.
    s.run.typed("CSec");
    for (auto r : rails) s.run.input(dn::Input::pickedCurve(r, s.curve(r)->PointAtStart()));
    s.run.input(dn::Input::enter());
    const size_t before = s.doc.objects().size();
    s.run.input(dn::Input::picked(P(12, -1)));  // x = 12 misses the arcs of radius 10 and 11.5, meets 13
    s.run.input(dn::Input::picked(P(12, 20)));
    CHECK(s.doc.objects().size() == before);
    CHECK(s.said.find("does not cross rail 1, 2") != std::string::npos);
    s.run.input(dn::Input::escape());
}

// Row 4: a curve with two triple knots: RemoveMultiKnot leaves no knot repeated, the shape within tolerance.
TEST(curve_remove_multi_knot)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    ON_NurbsCurve n(3, false, 4, 6);
    const ON_3dPoint cvs[] = {P(0, 0), P(2, 4), P(5, -1), P(8, 5), P(11, 0), P(14, 3)};
    for (int i = 0; i < 6; ++i) n.SetCV(i, cvs[i]);
    n.MakeClampedUniformKnotVector(1.0);
    const ON_NurbsCurve original(n);
    CHECK(n.InsertKnot(1.0, 3));
    CHECK(n.InsertKnot(2.0, 3));
    int repeated = 0;
    for (int k = 1; k < n.KnotCount(); ++k)
        if (n.Knot(k) == n.Knot(k - 1) && n.Knot(k) > n.Domain()[0] && n.Knot(k) < n.Domain()[1]) ++repeated;
    CHECK(repeated == 4);
    const auto id = s.doc.add(n);
    s.doc.setSelection({id});
    s.run.typed("RemoveMultiKnot");
    CHECK(!s.run.active());
    CHECK(s.said.find("4 knots removed") != std::string::npos);
    const auto* after = ON_NurbsCurve::Cast(s.doc.find(id)->geometry.get());
    CHECK(after != nullptr);
    if (!after) return;
    for (int k = 1; k < after->KnotCount(); ++k)
        if (after->Knot(k) > after->Domain()[0] && after->Knot(k) < after->Domain()[1]) CHECK(after->Knot(k) != after->Knot(k - 1));
    CHECK(after->CVCount() == original.CVCount());
    CHECK(worst(*after, [&](const ON_3dPoint& p) { return p.DistanceTo(original.PointAt(dn::closestParameter(original, p))); }) < tol);

    // A real corner (a triple knot the shape needs): kept, and reported.
    ON_NurbsCurve kink(3, false, 4, 7);
    const ON_3dPoint k7[] = {P(0, 0), P(1, 2), P(2, 4), P(3, 6), P(4, 4), P(5, 2), P(6, 0)};
    for (int i = 0; i < 7; ++i) kink.SetCV(i, k7[i]);
    const double knots[] = {0, 0, 0, 1, 1, 1, 2, 2, 2};
    for (int k = 0; k < 9; ++k) kink.SetKnot(k, knots[k]);
    CHECK(kink.IsValid());
    auto r = dn::removeMultiKnots(kink, tol);
    CHECK(!r.curve && r.kept == 1);
}

// Row 5: a half circle joined to a line: RebuildCrvNonUniform puts its knots closer on the arc than on the line, the
// deviation within tolerance.
TEST(curve_rebuild_non_uniform)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    ON_PolyCurve pc;
    pc.Append(new ON_ArcCurve(ON_Arc(ON_Circle(P(0, 0), 10), ON_Interval(0, ON_PI))));  // (10,0) over to (-10,0)
    pc.Append(new ON_LineCurve(P(-10, 0), P(-10, -20)));  // on down, tangent to the arc's end
    const ON_PolyCurve original(pc);
    const auto id = s.doc.add(pc);
    s.doc.setSelection({id});
    s.run.typed("RebuildCrvNonUniform");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto* n = ON_NurbsCurve::Cast(s.doc.find(id)->geometry.get());
    CHECK(n != nullptr);
    if (!n) return;
    CHECK(n->Degree() == 3);
    CHECK(n->CVCount() <= 100);
    CHECK(worst(*n, [&](const ON_3dPoint& p) { return p.DistanceTo(original.PointAt(dn::closestParameter(original, p))); }) < tol);
    CHECK(n->PointAtStart().DistanceTo(P(10, 0)) < 1e-9 && n->PointAtEnd().DistanceTo(P(-10, -20)) < 1e-9);
    // Knot values are lengths along the curve: the arc covers 0..10π, the line the 20 after.
    const double arcEnd = 10 * ON_PI;
    int onArc = 0, onLine = 0;
    for (int k = n->Order() - 1; k < n->CVCount(); ++k) {  // the distinct span starts (interior knots and the start)
        const double t = n->Knot(k);
        if (k > n->Order() - 1 && t == n->Knot(k - 1)) continue;
        if (t < arcEnd - 1e-9) ++onArc;
        else ++onLine;
    }
    const double arcDensity = onArc / arcEnd, lineDensity = onLine / 20.0;
    CHECK(onArc > 2);
    CHECK(arcDensity > 2 * lineDensity);
    // Still smooth where the arc runs into the line (tangent there).
    ON_3dPoint q;
    ON_3dVector below, above;
    n->Ev1Der(arcEnd, q, below, -1);
    n->Ev1Der(arcEnd, q, above, 1);
    CHECK(angleBetween(below, above) < 1e-6);
    CHECK(s.said.find("deviation") != std::string::npos);
}

// Row 6: an S curve with a line put into its middle: straight between the two points, tangent at both ends.
TEST(curve_insert_line_into_crv)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    ON_NurbsCurve sCurve(3, false, 4, 6);
    const ON_3dPoint cvs[] = {P(0, 0), P(4, 6), P(8, 6), P(12, -6), P(16, -6), P(20, 0)};
    for (int i = 0; i < 6; ++i) sCurve.SetCV(i, cvs[i]);
    sCurve.MakeClampedUniformKnotVector(1.0);
    const auto id = s.doc.add(sCurve);
    const double t0 = sCurve.Domain().ParameterAt(0.35), t1 = sCurve.Domain().ParameterAt(0.65);
    const ON_3dPoint A = sCurve.PointAt(t0), B = sCurve.PointAt(t1);
    s.run.typed("InsertLineIntoCrv");
    s.run.input(dn::Input::pickedCurve(id, A));
    s.run.input(dn::Input::pickedCurve(id, A));
    s.run.input(dn::Input::pickedCurve(id, B));
    CHECK(!s.run.active());
    const ON_Curve* c = s.curve(id);
    const auto* pc = ON_PolyCurve::Cast(c);
    CHECK(pc != nullptr);
    if (!pc) return;
    // The ends of the curve stay; the line from A to B is one of its pieces.
    CHECK(c->PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(20, 0)) < 1e-9);
    int lineAt = -1;
    for (int i = 0; i < pc->Count(); ++i) {
        const ON_Curve* seg = pc->SegmentCurve(i);
        if (seg->PointAtStart().DistanceTo(A) < tol && seg->PointAtEnd().DistanceTo(B) < tol && seg->IsLinear(1e-9)) lineAt = i;
    }
    CHECK(lineAt > 0 && lineAt + 1 < pc->Count());
    // Tangent (G1) at every joint.
    for (int i = 1; i < pc->Count(); ++i) {
        const ON_Curve* a = pc->SegmentCurve(i - 1);
        const ON_Curve* b = pc->SegmentCurve(i);
        CHECK(a->PointAtEnd().DistanceTo(b->PointAtStart()) < 1e-9);
        CHECK(angleBetween(a->TangentAt(a->Domain()[1]), b->TangentAt(b->Domain()[0])) < 1e-6);
    }
    // Blend=No: the line meets the curve with corners.
    const auto id2 = s.doc.add(sCurve);
    s.doc.clearSelection();
    s.run.typed("InsertLineIntoCrv");
    s.run.input(dn::Input::pickedCurve(id2, A));
    s.run.input(dn::Input::typed("Blend"));
    s.run.input(dn::Input::pickedCurve(id2, A));
    s.run.input(dn::Input::pickedCurve(id2, B));
    const auto* pc2 = ON_PolyCurve::Cast(s.curve(id2));
    CHECK(pc2 && pc2->Count() == 3);
    if (pc2 && pc2->Count() == 3) {
        CHECK(pc2->SegmentCurve(1)->PointAtStart().DistanceTo(A) < tol);
        CHECK(angleBetween(pc2->SegmentCurve(0)->TangentAt(pc2->SegmentCurve(0)->Domain()[1]), B - A) > 0.1);
    }
    s.run.typed("InsertLineIntoCrv");
    CHECK(s.run.promptLine().find("Blend=No") != std::string::npos);  // remembered
    s.run.input(dn::Input::escape());

    // A closed curve: the line cuts across, the rest of it stays.
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(50, 0), 5)));
    std::string why;
    const ON_Curve* cc = s.curve(circle);
    auto closed = dn::insertLineIntoCurve(*cc, cc->Domain().ParameterAt(0.1), cc->Domain().ParameterAt(0.4), true, tol, why);
    CHECK(closed && closed->IsClosed());
}

// Row 7: a curve 0.5 off a sphere: FitCurveToSurface gives a curve on the sphere (within tolerance).
TEST(curve_fit_curve_to_surface)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    ON_Brep* sphere = ON_BrepSphere(ON_Sphere(P(0, 0, 0), 10));
    CHECK(sphere != nullptr);
    if (!sphere) return;
    const auto sid = s.doc.add(*sphere);
    delete sphere;
    // A wavy curve, 0.5 outside the sphere at its control points.
    ON_NurbsCurve wave(3, false, 4, 7);
    for (int i = 0; i < 7; ++i) {
        const double a = -1.2 + 2.4 * i / 6.0, lat = 0.3 * std::sin(3.0 * i);
        wave.SetCV(i, P(10.5 * std::cos(lat) * std::cos(a), 10.5 * std::cos(lat) * std::sin(a), 10.5 * std::sin(lat)));
    }
    wave.MakeClampedUniformKnotVector(1.0);
    const auto cid = s.doc.add(wave);
    s.run.typed("FitCurveToSurface");
    s.run.input(dn::Input::pickedCurve(cid, wave.PointAtStart()));
    s.run.input(dn::Input::pickedFace(sid, 0, P(10, 0, 0)));
    CHECK(!s.run.active());
    const auto out = s.made<ON_Curve>();
    CHECK(out.size() == 1);
    if (out.size() != 1) return;
    CHECK(worst(*out[0], [](const ON_3dPoint& p) { return std::abs(P(0, 0, 0).DistanceTo(p) - 10); }, 1000) < tol);
    // It follows the original (seen from the centre): each point of the original pulled in lies on it.
    CHECK(worst(wave, [&](const ON_3dPoint& p) {
              const ON_3dPoint q = P(0, 0, 0) + 10.0 / P(0, 0, 0).DistanceTo(p) * (p - P(0, 0, 0));
              return q.DistanceTo(out[0]->PointAt(dn::closestParameter(*out[0], q)));
          }) < 2 * tol);
    ON_NurbsCurve nc;
    CHECK(out[0]->GetNurbForm(nc) && nc.CVCount() < 60);
}
