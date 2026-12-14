// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CurveThroughPt, CurveThroughPolyline, LineThroughPt (docs/commands/through_points.md, section 5).
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/ThroughPoints.h"
#include "core/commands/ThroughPointsCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

void resetOptions()
{
    dn::CurveThroughPtCommand::remembered(false) = {};
    dn::CurveThroughPtCommand::remembered(true) = {};
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        resetOptions();
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    ~Session() { resetOptions(); }
    std::vector<dn::ObjectId> addPoints(const std::vector<ON_3dPoint>& pts)
    {
        std::vector<dn::ObjectId> ids;
        for (const ON_3dPoint& p : pts) ids.push_back(doc.add(ON_Point(p)));
        return ids;
    }
    const ON_Curve* lastCurve() const
    {
        const ON_Curve* c = nullptr;
        for (const auto& o : doc.objects())
            if (const auto* k = ON_Curve::Cast(o.geometry.get())) c = k;
        return c;
    }
};

// Six points on a sine line, in a jumbled order.
std::vector<ON_3dPoint> sineInOrder()
{
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 6; ++i) pts.push_back(P(4.0 * i, 3 * std::sin(i * 0.9), 0.5 * i));
    return pts;
}
std::vector<ON_3dPoint> jumbled(const std::vector<ON_3dPoint>& p) { return {p[3], p[0], p[5], p[1], p[4], p[2]}; }

}  // namespace

TEST(through_points_1_interpolate_in_order)
{
    Session s;
    const auto inOrder = sineInOrder();
    const auto ids = s.addPoints(jumbled(inOrder));
    s.doc.setSelection(ids);
    s.run.typed("CurveThroughPt");
    CHECK(!s.run.active());
    const ON_Curve* c = s.lastCurve();
    CHECK(c != nullptr && s.doc.objects().size() == 7);
    if (!c) return;
    CHECK(s.doc.selected().size() == 1);
    // Through each point, in order along the curve.
    double last = -1e300;
    for (const ON_3dPoint& p : inOrder) {
        const double t = dn::closestParameter(*c, p);
        CHECK(c->PointAt(t).DistanceTo(p) < 1e-9);
        CHECK(t > last);
        last = t;
    }
    CHECK(c->PointAtStart().DistanceTo(inOrder.front()) < 1e-9 || c->PointAtStart().DistanceTo(inOrder.back()) < 1e-9);
    CHECK(c->Degree() == 3 && !c->IsClosed());
    CHECK(has(s.said, "1 curve made"));
}

TEST(through_points_1b_chain_order)
{
    const auto inOrder = sineInOrder();
    const auto chain = dn::chainNearest(jumbled(inOrder));
    CHECK(chain.size() == 6);
    const bool forward = chain.front().DistanceTo(inOrder.front()) < 1e-12;
    for (size_t i = 0; i < 6 && i < chain.size(); ++i) CHECK(chain[i].DistanceTo(inOrder[forward ? i : 5 - i]) < 1e-12);
}

TEST(through_points_2_control_points)
{
    Session s;
    const auto inOrder = sineInOrder();
    const auto ids = s.addPoints(jumbled(inOrder));
    s.run.typed("CurveThroughPt");
    CHECK(s.run.active() && has(s.run.promptLine(), "Type=Interpolate"));
    s.run.typed("Type");
    CHECK(has(s.run.promptLine(), "Type=ControlPoints"));
    s.doc.setSelection(ids);
    s.run.input(dn::Input::enter());
    const auto* n = ON_NurbsCurve::Cast(s.lastCurve());
    CHECK(n != nullptr);
    if (!n) return;
    CHECK(n->CVCount() == 6 && n->Degree() == 3);
    const bool forward = n->PointAtStart().DistanceTo(inOrder.front()) < 1e-12;
    for (int i = 0; i < 6 && i < n->CVCount(); ++i) {
        ON_3dPoint cv;
        n->GetCV(i, cv);
        CHECK(cv.DistanceTo(inOrder[size_t(forward ? i : 5 - i)]) < 1e-12);
    }
    // Remembered.
    CHECK(!dn::CurveThroughPtCommand::remembered(false).interpolate);
}

TEST(through_points_3_closed_periodic)
{
    Session s;
    std::vector<ON_3dPoint> ring;
    for (int i = 0; i < 7; ++i) ring.push_back(P(5 * std::cos(i * 2 * ON_PI / 7), 3 * std::sin(i * 2 * ON_PI / 7)));
    const auto ids = s.addPoints({ring[2], ring[5], ring[0], ring[3], ring[6], ring[1], ring[4]});
    s.run.typed("CurveThroughPt");
    s.run.typed("Closed");
    CHECK(has(s.run.promptLine(), "Closed=Yes"));
    s.doc.setSelection(ids);
    s.run.input(dn::Input::enter());
    const ON_Curve* c = s.lastCurve();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->IsClosed() && c->IsPeriodic());
    for (const ON_3dPoint& p : ring) CHECK(c->PointAt(dn::closestParameter(*c, p)).DistanceTo(p) < 1e-9);
    // With ControlPoints too (Closed=Yes remembered; the points selected first: it runs at once).
    CHECK(dn::CurveThroughPtCommand::remembered(false).closed);
    s.doc.setSelection(ids);
    s.run.start("CurveThroughPt", "Control point");
    const auto* n = ON_NurbsCurve::Cast(s.lastCurve());
    CHECK(n != nullptr && n->IsClosed() && n->IsPeriodic());
}

TEST(through_points_4_polyline)
{
    Session s;
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(0, 0), P(5, 2), P(9, -1), P(14, 3), P(18, 0)}) pl.Append(p);
    const auto id = s.doc.add(ON_PolylineCurve(pl));
    s.doc.setSelection({id});
    s.run.typed("CurveThroughPolyline");
    CHECK(s.doc.objects().size() == 2 && s.doc.find(id) != nullptr);  // the polyline is still there
    const ON_Curve* c = s.lastCurve();
    CHECK(c != nullptr && ON_PolylineCurve::Cast(c) == nullptr);
    if (c)
        for (int i = 0; i < pl.Count(); ++i) CHECK(c->PointAt(dn::closestParameter(*c, pl[i])).DistanceTo(pl[i]) < 1e-9);
    // The toolbar's left click: the vertices as control points.
    s.doc.setSelection({id});
    s.run.start("CurveThroughPolyline", "Control point");
    const auto* n = ON_NurbsCurve::Cast(s.lastCurve());
    CHECK(n != nullptr && n->CVCount() == 5);
    // A closed polyline gives a closed curve.
    ON_Polyline sq;
    for (const ON_3dPoint& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) sq.Append(p);
    const auto isq = s.doc.add(ON_PolylineCurve(sq));
    s.doc.setSelection({isq});
    s.run.start("CurveThroughPolyline", "Interpolated");
    CHECK(s.lastCurve()->IsClosed() && s.lastCurve()->IsPeriodic());
    // Not a polyline: asks.
    const auto arc = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
    s.doc.setSelection({arc});
    s.run.typed("CurveThroughPolyline");
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
}

TEST(through_points_5_line_through_noisy_points)
{
    Session s;
    // 20 points near a line, off it by up to 0.05 in both directions across it.
    ON_3dVector dir(3, 1, 0.5);
    dir.Unitize();
    ON_3dVector a = ON_CrossProduct(dir, ON_3dVector(0, 0, 1)), b;
    a.Unitize();
    b = ON_CrossProduct(dir, a);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 20; ++i)
        pts.push_back(P(1, 2, 3) + (i * 1.3) * dir + 0.05 * std::sin(i * 2.7) * a + 0.05 * std::cos(i * 1.9) * b);
    const auto ids = s.addPoints({pts.rbegin(), pts.rend()});
    s.doc.setSelection(ids);
    s.run.typed("LineThroughPt");
    const auto* l = ON_LineCurve::Cast(s.lastCurve());
    CHECK(l != nullptr);
    if (!l) return;
    ON_3dVector got = l->m_line.Direction();
    got.Unitize();
    CHECK(std::fabs(got * dir) > std::cos(ON_PI / 180));  // within 1 degree
    // From the projection of one end point to that of the other.
    CHECK(std::fabs(l->m_line.Length() - 19 * 1.3) < 0.1);
    CHECK(has(s.said, "Line through 20 points; the farthest is 0.0"));
    double off = 0;
    ON_Line line;
    CHECK(dn::fitLine(pts, line, off) && off > 0.02 && off < 0.0708);
}

TEST(through_points_6_one_point)
{
    Session s;
    const auto ids = s.addPoints({P(1, 2, 3)});
    for (const char* cmd : {"CurveThroughPt", "LineThroughPt"}) {
        s.doc.setSelection(ids);
        s.said.clear();
        s.run.typed(cmd);
        CHECK(!s.run.active());
        CHECK(s.doc.objects().size() == 1);
        CHECK(has(s.said, "No curve made") || has(s.said, "No line made"));
    }
    // Closed needs three.
    const auto two = s.addPoints({P(5, 5), P(9, 9)});
    s.run.typed("CurveThroughPt");
    s.run.typed("Closed");
    s.doc.setSelection(two);
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == 3);
    CHECK(!dn::CurveThroughPtCommand::remembered(false).closed);  // nothing made: not remembered
}

TEST(through_points_7_undo_escape_remembered)
{
    Session s;
    const auto ids = s.addPoints(sineInOrder());
    const size_t start = s.doc.objects().size();
    s.run.typed("CurveThroughPt");
    s.run.typed("Degree");
    s.run.typed("2");
    CHECK(has(s.run.promptLine(), "Degree=2"));
    s.run.typed("Type");
    s.doc.setSelection(ids);
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == start + 1);
    CHECK(s.lastCurve()->Degree() == 2);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == start);
    // Remembered.
    s.doc.clearSelection();
    s.run.typed("CurveThroughPt");
    CHECK(has(s.run.promptLine(), "Degree=2") && has(s.run.promptLine(), "Type=ControlPoints"));
    // Esc: nothing made, nothing remembered.
    s.run.typed("Closed");
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == start);
    CHECK(!dn::CurveThroughPtCommand::remembered(false).closed);
    s.run.typed("LineThroughPt");
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == start);
    // LineThroughPt in one undo step.
    s.doc.setSelection(ids);
    s.run.typed("LineThroughPt");
    CHECK(s.doc.objects().size() == start + 1);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == start);
}
