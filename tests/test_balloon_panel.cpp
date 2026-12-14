// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Balloon panel's commands (docs/commands/balloon.md, 修正 2026-11-17): the settings shared by the panel and
// BalloonTube, the next tube's colour and BalloonColor, BalloonTween, BalloonArray (linear, polar) and BalloonMirror.
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Balloon.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Inflate.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::historySettings() = dn::HistorySettings{};
        dn::balloonSettings() = dn::BalloonSettings{};
        dn::balloonSettings().snap = false;  // the tests' points are where they are given
        dn::rememberedInflateOptions() = dn::InflateOptions{};
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(const std::string& t) { run.typed(t); }
    void point(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
    void enter() { run.input(dn::Input::enter()); }
    std::vector<dn::ObjectId> balloons(bool spheres = false) const
    {
        std::vector<dn::ObjectId> out;
        for (const auto& o : doc.objects())
            if (auto i = dn::balloonInfo(*o.geometry); i && i->sphere == spheres) out.push_back(o.id);
        return out;
    }
    dn::ObjectId tube(const std::vector<ON_3dPoint>& pts, double radius, bool closed = false)
    {
        dn::balloonSettings().radius = radius;
        dn::balloonSettings().closed = closed;
        run.start("BalloonTube");
        for (const auto& p : pts) point(p);
        enter();
        const auto t = doc.selected();
        return t.size() == 1 ? t[0] : 0;
    }
    dn::BalloonInfo info(dn::ObjectId id) const { return dn::balloonCurrentInfo(doc, id).value_or(dn::BalloonInfo{}); }
};

bool same(const ON_Color& a, const ON_Color& b) { return a.Red() == b.Red() && a.Green() == b.Green() && a.Blue() == b.Blue(); }

}  // namespace

// The panel's settings are BalloonTube's: set before it starts they are its options; changed while drawing (typed as
// options) they reach the tube being drawn; options typed show in the panel.
TEST(balloon_panel_settings_shared)
{
    Session s;
    dn::balloonSettings().radius = 0.7;
    s.run.start("BalloonTube");
    s.point(P(0, 0));
    s.point(P(4, 1));
    s.type("Radius=0.4");  // the panel's Radius while drawing: typed as the option
    CHECK(std::abs(dn::balloonSettings().radius - 0.4) < 1e-12);
    s.point(P(8, 0));
    s.enter();
    const auto tubes = s.balloons();
    CHECK(tubes.size() == 1);
    if (tubes.empty()) return;
    CHECK(std::abs(s.info(tubes[0]).radius - 0.4) < 1e-12);
    s.run.start("BalloonTube");
    s.type("Radius=0.3");
    s.type("Closed=Yes");
    s.type("Curve=Chordal");
    CHECK(std::abs(dn::balloonSettings().radius - 0.3) < 1e-12);
    CHECK(dn::balloonSettings().closed);
    CHECK(dn::balloonSettings().kind == dn::BalloonCurve::Chordal);
    s.run.input(dn::Input::escape());
    // Inflate's options are the panel's too.
    dn::rememberedInflateOptions().pressure = 2.5;
    CHECK(std::abs(dn::rememberedInflateOptions().pressure - 2.5) < 1e-12);
}

// The swatch picked is the next tube's colour (the tube and its centerline); BalloonColor colours the balloons selected
// in one undo step, and with nothing selected only sets the next colour.
TEST(balloon_panel_colour)
{
    Session s;
    const ON_Color red = dn::balloonSwatches()[1];
    dn::balloonSettings().color = red;
    const dn::ObjectId t = s.tube({P(0, 0), P(5, 0)}, 0.5);
    CHECK(t != 0);
    if (!t) return;
    const dn::ObjectId c = dn::balloonCenterlineOf(s.doc, t);
    CHECK(c != 0);
    CHECK(same(s.doc.find(t)->color, red));
    CHECK(c && same(s.doc.find(c)->color, red));
    // Colour parsing.
    CHECK(dn::balloonColorOf("#00ff80") && same(*dn::balloonColorOf("#00ff80"), ON_Color(0, 255, 128)));
    CHECK(dn::balloonColorOf("10,20,30") && same(*dn::balloonColorOf("10,20,30"), ON_Color(10, 20, 30)));
    CHECK(dn::balloonColorOf("3") && same(*dn::balloonColorOf("3"), dn::balloonSwatches()[2]));
    CHECK(dn::balloonColorOf("ByLayer") && *dn::balloonColorOf("ByLayer") == ON_Color::UnsetColor);
    CHECK(!dn::balloonColorOf("300,0,0") && !dn::balloonColorOf("#12"));
    CHECK(dn::balloonColorText(ON_Color(0, 255, 128)) == "#00ff80");
    // The centerline picked stands for its tube.
    s.doc.setSelection({c});
    s.run.start("BalloonColor", "Color=#00ff80");
    CHECK(!s.run.active());
    CHECK(same(s.doc.find(t)->color, ON_Color(0, 255, 128)));
    CHECK(same(s.doc.find(c)->color, ON_Color(0, 255, 128)));
    CHECK(same(dn::balloonSettings().color, ON_Color(0, 255, 128)));
    s.doc.undo();
    CHECK(same(s.doc.find(t)->color, red));
    // Nothing selected: the next colour only.
    s.doc.clearSelection();
    s.run.start("BalloonColor", "Color=5");
    CHECK(!s.run.active());
    CHECK(same(dn::balloonSettings().color, dn::balloonSwatches()[4]));
    CHECK(same(s.doc.find(t)->color, red));
}

// Array: Count in all, Spacing along the axis; each copy a balloon of its own with a centerline and History.
TEST(balloon_panel_array_linear)
{
    Session s;
    dn::balloonSettings().color = dn::balloonSwatches()[0];
    const dn::ObjectId t = s.tube({P(0, 0), P(3, 1), P(6, 0)}, 0.5);
    CHECK(t != 0);
    if (!t) return;
    s.doc.setSelection({t});
    s.run.start("BalloonArray", "Mode=Linear Count=4 Axis=Y Spacing=3");
    CHECK(!s.run.active());
    const auto tubes = s.balloons();
    CHECK(tubes.size() == 4);
    int found = 0;
    for (dn::ObjectId id : tubes) {
        if (id == t) continue;
        const auto i = s.info(id);
        CHECK(std::abs(i.radius - 0.5) < 1e-12);
        CHECK(i.through.size() == 3);
        CHECK(dn::balloonCenterlineOf(s.doc, id) != 0);
        CHECK(same(s.doc.find(id)->color, dn::balloonSwatches()[0]));
        const double dy = i.through.empty() ? 0 : i.through[0].y;
        for (int k = 1; k <= 3; ++k)
            if (std::abs(dy - 3 * k) < 1e-9 && i.through[2].DistanceTo(P(6, 3 * k)) < 1e-9) ++found;
    }
    CHECK(found == 3);
    // One undo step; made again for the History check.
    s.doc.undo();
    CHECK(s.balloons().size() == 1);
    s.doc.setSelection({t});
    s.run.start("BalloonArray");  // the settings remembered
    CHECK(s.balloons().size() == 4);
    // History on a copy: its centerline moved, its tube follows.
    const dn::ObjectId copy = s.balloons().back();
    const dn::ObjectId line = dn::balloonCenterlineOf(s.doc, copy);
    if (line) {
        auto moved = std::unique_ptr<ON_Geometry>(s.doc.find(line)->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(0, 0, 5);
        moved->Transform(xf);
        s.doc.beginUndo("Move");
        s.doc.replace(line, *moved, &xf);
        s.doc.endUndo();
        const dn::ObjectId again = dn::balloonTubeOf(s.doc, line);
        CHECK(again != 0);
        ON_BoundingBox bb = again ? s.doc.find(again)->geometry->BoundingBox() : ON_BoundingBox();
        CHECK(bb.IsValid() && bb.m_min.z > 4);
    }
}

// Polar: evenly round the axis through the centre.
TEST(balloon_panel_array_polar)
{
    Session s;
    const dn::ObjectId t = s.tube({P(5, 0), P(7, 0)}, 0.4);
    const dn::ObjectId sp = dn::addBalloonSphere(s.doc, P(10, 0, 1), 0.6);
    CHECK(t && sp);
    s.doc.setSelection({t, sp});
    s.run.start("BalloonArray", "Mode=Polar Count=6 Axis=Z Center=1,0,0");
    CHECK(!s.run.active());
    CHECK(s.balloons().size() == 6);
    CHECK(s.balloons(true).size() == 6);
    int at = 0;
    for (dn::ObjectId id : s.balloons(true)) {
        const auto i = s.info(id);
        const ON_3dVector v = i.center - P(1, 0, 1);
        const double a = std::atan2(v.y, v.x) * 180 / ON_PI;
        const double k = (a < -1e-9 ? a + 360 : a) / 60;
        if (std::abs(v.Length() - 9) < 1e-9 && std::abs(k - std::round(k)) < 1e-9 && std::abs(i.radius - 0.6) < 1e-12) ++at;
    }
    CHECK(at == 6);
}

// Mirror across the plane through the centre square to the axis; a tube's points and a sphere mirrored.
TEST(balloon_panel_mirror)
{
    Session s;
    const dn::ObjectId t = s.tube({P(2, 0), P(4, 3), P(6, 1, 2)}, 0.5);
    const dn::ObjectId sp = dn::addBalloonSphere(s.doc, P(3, 2, 1), 0.5);
    CHECK(t && sp);
    // Without a selection it asks; the centerline picked stands for the tube.
    s.doc.clearSelection();
    s.run.start("BalloonMirror", "Axis=X Center=1,0,0");
    CHECK(s.run.active() && s.run.prompt().selectObjects);
    s.doc.setSelection({dn::balloonCenterlineOf(s.doc, t), sp});
    s.enter();
    CHECK(!s.run.active());
    CHECK(s.balloons().size() == 2 && s.balloons(true).size() == 2);
    bool tubeOk = false, sphereOk = false;
    for (dn::ObjectId id : s.balloons())
        if (id != t) {
            const auto i = s.info(id);
            tubeOk = i.through.size() == 3 && i.through[0].DistanceTo(P(0, 0)) < 1e-9 && i.through[1].DistanceTo(P(-2, 3)) < 1e-9 &&
                     i.through[2].DistanceTo(P(-4, 1, 2)) < 1e-9;
        }
    for (dn::ObjectId id : s.balloons(true))
        if (id != sp) sphereOk = s.info(id).center.DistanceTo(P(-1, 2, 1)) < 1e-9;
    CHECK(tubeOk);
    CHECK(sphereOk);
}

// Tween: in-between tubes lined up with the first (the second drawn the other way round), radius and colour blended;
// loops lined up whatever their starts; spheres; an open tube and a loop refused.
TEST(balloon_panel_tween)
{
    Session s;
    dn::balloonSettings().color = ON_Color(200, 0, 0);
    const dn::ObjectId a = s.tube({P(0, 0), P(5, 1), P(10, 0)}, 0.5);
    dn::balloonSettings().color = ON_Color(0, 0, 200);
    const dn::ObjectId b = s.tube({P(10, 8), P(5, 9), P(0, 8)}, 1.0);  // the other way round
    CHECK(a && b);
    s.doc.setSelection({a, b});
    s.run.start("BalloonTween", "Count=3");
    CHECK(!s.run.active());
    const auto made = s.doc.selected();
    CHECK(made.size() == 3);
    for (size_t k = 0; k < made.size(); ++k) {
        const double t = double(k + 1) / 4;
        const auto i = s.info(made[k]);
        CHECK(std::abs(i.radius - (0.5 + 0.5 * t)) < 1e-9);
        CHECK(!i.through.empty() && i.through.front().DistanceTo(P(0, 8 * t)) < 1e-6);  // starts at x = 0: not crossed over
        CHECK(!i.through.empty() && i.through.back().DistanceTo(P(10, 8 * t)) < 1e-6);
        const ON_Color c = s.doc.find(made[k])->color;
        CHECK(std::abs(c.Red() - 200 * (1 - t)) <= 1 && std::abs(c.Blue() - 200 * t) <= 1);
        CHECK(dn::balloonCenterlineOf(s.doc, made[k]) != 0);
    }
    // Loops: circles of radius 2 and 4, the second's points starting a third of the way round and going the other way.
    std::vector<ON_3dPoint> small, big;
    for (int k = 0; k < 8; ++k) {
        const double u = 2 * ON_PI * k / 8;
        small.push_back(P(2 * std::cos(u), 2 * std::sin(u), 0));
        const double w = 2 * ON_PI / 3 - 2 * ON_PI * k / 8;
        big.push_back(P(4 * std::cos(w), 4 * std::sin(w), 0));
    }
    const dn::ObjectId la = s.tube(small, 0.3, true), lb = s.tube(big, 0.3, true);
    CHECK(la && lb);
    s.doc.setSelection({la, lb});
    s.run.start("BalloonTween", "Count=1");
    const auto ring = s.doc.selected();
    CHECK(ring.size() == 1);
    if (ring.size() == 1) {
        const auto i = s.info(ring[0]);
        CHECK(i.closed);
        double lo = 1e9, hi = 0;
        for (const auto& p : i.through) {
            const double r = ON_3dVector(p).Length();
            lo = std::min(lo, r), hi = std::max(hi, r);
        }
        std::printf("  in-between loop radius %.4f .. %.4f (3 wanted)\n", lo, hi);
        CHECK(lo > 2.9 && hi < 3.1);
    }
    // Spheres.
    const dn::ObjectId s1 = dn::addBalloonSphere(s.doc, P(0, 0, 10), 1), s2 = dn::addBalloonSphere(s.doc, P(4, 0, 10), 2);
    s.doc.setSelection({s1, s2});
    s.run.start("BalloonTween", "Count=1");
    const auto mid = s.doc.selected();
    CHECK(mid.size() == 1 && s.info(mid[0]).sphere && s.info(mid[0]).center.DistanceTo(P(2, 0, 10)) < 1e-9 &&
          std::abs(s.info(mid[0]).radius - 1.5) < 1e-9);
    // An open tube and a loop: refused, nothing made.
    const size_t before = s.doc.objects().size();
    std::string why;
    CHECK(dn::balloonTween(s.doc, a, la, 2, &why).empty() && !why.empty());
    CHECK(s.doc.objects().size() == before);
}
