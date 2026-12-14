// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RevCloud (docs/commands/rev_cloud.md, section 5).
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/RevCloud.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_PolylineCurve closedPolyline(const std::vector<ON_3dPoint>& pts)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    pl.Append(pts.front());
    return ON_PolylineCurve(pl);
}

// Whether `p` lies inside the polygon `pts` (in the xy plane).
bool inside(const std::vector<ON_3dPoint>& pts, const ON_3dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++)
        if ((pts[i].y > p.y) != (pts[j].y > p.y) &&
            p.x < (pts[j].x - pts[i].x) * (p.y - pts[i].y) / (pts[j].y - pts[i].y) + pts[i].x)
            in = !in;
    return in;
}

struct Look {
    bool closed = false, allArcs = true;
    int arcs = 0;
    double shortest = 1e300, longest = 0;
};
Look look(const ON_Curve& c)
{
    Look l;
    l.closed = c.IsClosed();
    const auto* pc = ON_PolyCurve::Cast(&c);
    if (!pc) return l;
    l.arcs = pc->Count();
    for (int i = 0; i < pc->Count(); ++i) {
        const ON_Curve* s = pc->SegmentCurve(i);
        if (!ON_ArcCurve::Cast(s)) l.allArcs = false;
        const double chord = s->PointAtStart().DistanceTo(s->PointAtEnd());
        l.shortest = std::min(l.shortest, chord);
        l.longest = std::max(l.longest, chord);
    }
    return l;
}

// Every arc's middle outside the outline.
bool bulgesOut(const ON_Curve& c, const std::vector<ON_3dPoint>& outline)
{
    const auto* pc = ON_PolyCurve::Cast(&c);
    if (!pc) return false;
    for (int i = 0; i < pc->Count(); ++i) {
        const ON_Curve* s = pc->SegmentCurve(i);
        if (inside(outline, s->PointAt(s->Domain().Mid()))) return false;
    }
    return true;
}

const std::vector<ON_3dPoint> kRect = {P(0, 0), P(20, 0), P(20, 10), P(0, 10)};

}  // namespace

TEST(rev_cloud_1_rectangle_object)
{
    const double tol = 0.001;
    // Either way round: the arcs bulge out.
    for (bool reversed : {false, true}) {
        std::vector<ON_3dPoint> pts = kRect;
        if (reversed) std::reverse(pts.begin(), pts.end());
        dn::RevCloudResult r = dn::revCloud(closedPolyline(pts), 2, tol);
        CHECK(r.curve != nullptr);
        if (!r.curve) continue;
        const Look l = look(*r.curve);
        CHECK(l.closed && l.allArcs && l.arcs == 30 && r.arcs == 30);
        CHECK(l.shortest >= 1.6 && l.longest <= 2.4);
        CHECK(bulgesOut(*r.curve, kRect));
        ON_Plane pl;
        CHECK(r.curve->IsPlanar(&pl, tol) && std::abs(std::abs(pl.zaxis.z) - 1) < 1e-9);
    }
    // Refused: an open curve, a curve not in a plane.
    ON_LineCurve line(P(0, 0), P(10, 0));
    CHECK(!dn::revCloud(line, 2, tol).curve);
    CHECK(!dn::revCloud(closedPolyline({P(0, 0), P(10, 0, 3), P(10, 10), P(0, 10, -2)}), 2, tol).curve);
}

TEST(rev_cloud_2_circle)
{
    const ON_ArcCurve circle(ON_Circle(ON_Plane::World_xy, 10));
    dn::RevCloudResult r = dn::revCloud(circle, 2, 0.001);
    CHECK(r.curve != nullptr);
    if (!r.curve) return;
    const Look l = look(*r.curve);
    CHECK(l.closed && l.allArcs && l.arcs == 31);
    CHECK(l.shortest >= 1.6 && l.longest <= 2.4);
    for (int i = 0; i < r.curve->Count(); ++i) {
        const ON_Curve* s = r.curve->SegmentCurve(i);
        CHECK(std::abs(ON_3dVector(s->PointAtStart()).Length() - 10) < 1e-9);
        CHECK(ON_3dVector(s->PointAt(s->Domain().Mid())).Length() > 10.3);  // out from the circle
    }
    // Default arc length: a fortieth of the view's width, whole.
    CHECK(dn::defaultCloudArcLength(300) == 8 && dn::defaultCloudArcLength(40) == 1 && std::abs(dn::defaultCloudArcLength(10) - 0.3) < 1e-12);
}

TEST(rev_cloud_2b_default_from_view)
{
    // The first run (nothing remembered yet; the tests run in file order): a fortieth of the view's width.
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::Make2DView v = dn::Make2DView::standard("Top");
    v.halfWidth = 150;
    run.setViewLookup([v](const std::string&) { return std::optional<dn::Make2DView>(v); });
    run.typed("RevCloud");
    CHECK(run.promptLine().find("ArcLength=8 ") != std::string::npos);
    run.input(dn::Input::escape());
}

TEST(rev_cloud_3_4_5_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    // 3: Rectangle by two corners, ArcLength typed.
    run.typed("RevCloud");
    run.input(dn::Input::typed("ArcLength"));
    run.input(dn::Input::typed("2"));
    run.input(dn::Input::typed("Rectangle"));
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(20, 10)));
    CHECK(doc.objects().size() == 1 && said.find("1 revision cloud made (30 arcs).") != std::string::npos);
    CHECK(doc.selected().size() == 1);
    if (doc.objects().size() == 1) {
        const auto* c = ON_Curve::Cast(doc.objects().front().geometry.get());
        CHECK(c != nullptr);
        if (c) {
            const Look l = look(*c);
            CHECK(l.closed && l.allArcs && l.arcs == 30 && l.shortest >= 1.6 && l.longest <= 2.4 && bulgesOut(*c, kRect));
        }
    }
    // 5: one Undo takes it away.
    run.typed("Undo");
    CHECK(doc.objects().empty());

    // 4: Polygon, five points; the arc length (2) remembered from the finished run.
    said.clear();
    run.typed("RevCloud");
    CHECK(run.promptLine().find("ArcLength=2") != std::string::npos);
    run.input(dn::Input::typed("Polygon"));
    const std::vector<ON_3dPoint> five = {P(0, 0), P(12, -2), P(16, 8), P(6, 14), P(-3, 7)};
    for (const ON_3dPoint& p : five) run.input(dn::Input::picked(p));
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 1);
    if (doc.objects().size() == 1) {
        const auto* c = ON_Curve::Cast(doc.objects().front().geometry.get());
        CHECK(c && c->IsClosed() && look(*c).allArcs && bulgesOut(*c, five));
    }
    run.typed("Undo");

    // Object: a closed curve picked, the input kept by default (DeleteInput=No); deleted when asked.
    const auto rect = doc.add(closedPolyline(kRect));
    run.typed("RevCloud");
    doc.setSelection({rect});
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 2 && doc.find(rect) && doc.selected().size() == 1 && doc.selected().front() != rect);
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
    doc.setSelection({rect});
    run.typed("RevCloud");  // selected first: done at once
    CHECK(doc.objects().size() == 2 && doc.find(rect));
    run.typed("Undo");
    doc.clearSelection();
    run.typed("RevCloud");
    run.input(dn::Input::typed("DeleteInput"));
    doc.setSelection({rect});
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 1 && !doc.find(rect));
    run.typed("Undo");
    CHECK(doc.objects().size() == 1 && doc.find(rect));

    // 5: Escape makes nothing, and what was typed in that run is not remembered.
    run.typed("RevCloud");
    run.input(dn::Input::typed("ArcLength"));
    run.input(dn::Input::typed("5"));
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 1);
    run.typed("RevCloud");
    CHECK(run.promptLine().find("ArcLength=2") != std::string::npos);
    CHECK(run.promptLine().find("DeleteInput=Yes") != std::string::npos);  // kept from the finished run
    run.input(dn::Input::typed("DeleteInput"));
    run.input(dn::Input::typed("Rectangle"));
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(4, 4)));
    run.typed("Undo");
}

// ---- batch 19 (docs/commands/rev_cloud.md 第 7 节); last in the file: they leave ArcLength remembered.
namespace {
struct B19Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    B19Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};
ON_3dPoint B19P(double x, double y) { return ON_3dPoint(x, y, 0); }
}  // namespace


TEST(b19_rev_cloud_freehand)
{
    B19Session s;
    s.type({"RevCloud", "ArcLength", "2", "Freehand"});
    CHECK(s.run.prompt().brushDrag);
    for (int i = 0; i <= 400; ++i) {
        const double a = 2 * ON_PI * i / 400.0;
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.point = B19P(10 * std::cos(a), 10 * std::sin(a));
        in.part = i == 0 ? 0 : i == 400 ? 2 : 1;
        s.run.input(in);
    }
    CHECK(!s.run.active());
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1);
    if (sel.size() != 1) return;
    const auto* pc = ON_PolyCurve::Cast(s.doc.find(sel[0])->geometry.get());
    CHECK(pc && pc->IsClosed());
    if (!pc) return;
    bool arcs = true;
    for (int i = 0; i < pc->Count(); ++i) arcs = arcs && ON_ArcCurve::Cast(pc->SegmentCurve(i));
    CHECK(arcs);
    CHECK(pc->Count() >= 28 && pc->Count() <= 34);
    // A short scribble does not make a cloud.
    B19Session t;
    t.type({"RevCloud", "ArcLength", "2", "Freehand"});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.point = B19P(0, 0), in.part = 0;
    t.run.input(in);
    in.point = B19P(1, 0), in.part = 2;
    t.run.input(in);
    CHECK(t.run.active() && t.doc.objects().empty());
}

TEST(b19_rev_cloud_calligraphy)
{
    B19Session s;
    ON_Polyline box;
    for (const auto& p : {B19P(0, 0), B19P(20, 0), B19P(20, 10), B19P(0, 10), B19P(0, 0)}) box.Append(p);
    const dn::ObjectId r = s.doc.add(ON_PolylineCurve(box));
    s.type({"RevCloud", "ArcLength", "2", "Style"});
    CHECK(s.run.promptLine().find("Style=Calligraphy") != std::string::npos);
    s.doc.select(r);
    s.run.typed("");
    CHECK(!s.run.active());
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 2);  // the cloud and its inner edge
    if (sel.size() != 2) return;
    const auto* outer = ON_Curve::Cast(s.doc.find(sel[0])->geometry.get());
    const auto* inner = ON_Curve::Cast(s.doc.find(sel[1])->geometry.get());
    CHECK(outer && inner && inner->IsClosed());
    if (!outer || !inner) return;
    const ON_BoundingBox ob = outer->BoundingBox(), ib = inner->BoundingBox();
    CHECK(ob.Includes(ib) && ib.Diagonal().Length() < ob.Diagonal().Length());
    // Thin at the points (the band 0.2 wide), thick in the middle of each arc.
    const auto* oc = ON_PolyCurve::Cast(outer);
    CHECK(oc && inner->PointAtStart().DistanceTo(oc->PointAtStart()) < 0.25);
    CHECK(dn::calligraphyInner(*oc, 0.2) != nullptr);
    // Style is remembered for the next cloud.
    B19Session t;
    const dn::ObjectId r2 = t.doc.add(ON_PolylineCurve(box));
    t.run.typed("RevCloud");
    CHECK(t.run.promptLine().find("Style=Calligraphy") != std::string::npos);
    t.type({"Style"});  // back to Normal, remembered once this cloud is made (other tests expect Normal)
    t.doc.select(r2);
    t.run.typed("");
    CHECK(!t.run.active() && t.doc.selected().size() == 1);
}
