// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Helix and Spiral (docs/commands/helix_spiral.md, section 5).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Helix.h"
#include "core/Pipe.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// The largest distance from the true curve to the fitted one, sampled closely.
double deviation(const ON_NurbsCurve& c, const dn::HelixSpec& s)
{
    double worst = 0;
    for (int i = 0; i <= 4000; ++i) {
        const double t = double(i) / 4000;
        const ON_3dPoint q = dn::helixPoint(s, t);
        worst = std::max(worst, c.PointAt(dn::closestParameter(c, q)).DistanceTo(q));
    }
    return worst;
}
dn::HelixSpec spec(double length, double r0, double r1, double turns, bool left = false)
{
    dn::HelixSpec s;
    s.frame = ON_xy_plane;
    s.length = length;
    s.r0 = r0;
    s.r1 = r1;
    s.turns = turns;
    s.left = left;
    return s;
}
}  // namespace

TEST(helix_core_accuracy)
{
    for (const auto& s : {spec(10, 5, 5, 4), spec(10, 2, 6, 3), spec(0, 1, 5, 4), spec(100, 50, 50, 2.25), spec(3, 0.5, 0.5, 30)}) {
        auto c = dn::helixCurve(s);
        CHECK(c != nullptr);
        if (!c) continue;
        const double dev = deviation(*c, s);
        if (!(dev < 0.0005)) std::fprintf(stderr, "  r %g..%g turns %g: deviation %g\n", s.r0, s.r1, s.turns, dev);
        CHECK(dev < 0.0005);  // within half the tolerance (0.001)
        CHECK(c->IsValid());
        // Spans a turn: 8, doubled as needed; a radius of 5 needs 16.
        const int perTurn = int(std::lround((c->CVCount() - 3) / s.turns));
        std::fprintf(stderr, "  r %g..%g, %g turns: %d spans a turn, deviation %.2g\n", s.r0, s.r1, s.turns, perTurn, dev);
    }
    CHECK(!dn::helixCurve(spec(10, 0, 0, 4)));
    CHECK(!dn::helixCurve(spec(10, 5, 5, 0)));
    CHECK(!dn::helixCurve(spec(0, 5, 5, 4)));  // flat and the same radius: a circle traced over, not a spiral
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said = m; });
        // ReverseTwist is remembered from the last curve made: make one right-handed, then take it away.
        type({"Helix", "0,0,0", "0,0,1"});
        for (const auto& o : run.prompt().options)
            if (o.name == "ReverseTwist" && o.value == "Yes") run.typed("ReverseTwist");
        type({"1", "Undo"});
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Curve* last() const
    {
        return doc.objects().empty() ? nullptr : ON_Curve::Cast(doc.objects().back().geometry.get());
    }
};
// Radius from the z axis through `c`, and the turning angle (unwrapped) of points along a curve.
double distToZ(const ON_3dPoint& p, const ON_3dPoint& c = ON_3dPoint::Origin) { return std::hypot(p.x - c.x, p.y - c.y); }
double windings(const ON_Curve& c)  // signed, about +z
{
    double total = 0, prev = 0;
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= 2000; ++i) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(i / 2000.0));
        const double a = std::atan2(p.y, p.x);
        if (i > 0) {
            double da = a - prev;
            while (da > ON_PI) da -= 2 * ON_PI;
            while (da < -ON_PI) da += 2 * ON_PI;
            total += da;
        }
        prev = a;
    }
    return total / (2 * ON_PI);
}
}  // namespace

TEST(helix_1_2_basic)
{
    Session s;
    s.type({"Helix", "0,0,0", "0,0,10", "Turns", "4", "5,0,0"});
    CHECK(!s.run.active());
    const ON_Curve* c = s.last();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->PointAtStart().DistanceTo(P(5, 0, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(5, 0, 10)) < 1e-9);
    double worst = 0;
    const ON_Interval d = c->Domain();
    for (int i = 0; i <= 500; ++i) worst = std::max(worst, std::abs(distToZ(c->PointAt(d.ParameterAt(i / 500.0))) - 5));
    CHECK(worst < 0.0005);
    CHECK(std::abs(windings(*c) - 4) < 1e-3);  // counterclockwise seen from above: right-handed going up
    CHECK(s.doc.selected().size() == 1);
}

TEST(helix_3_pitch_and_turns)
{
    Session s;
    s.type({"Helix", "0,0,0", "0,0,10", "Pitch", "2.5", "5,0,0"});
    CHECK(s.last() && std::abs(windings(*s.last()) - 4) < 1e-3);
    // Turns given again: the pitch follows.
    s.type({"Helix", "0,0,0", "0,0,10", "Turns", "5", "5,0,0"});
    CHECK(s.last() && std::abs(windings(*s.last()) - 5) < 1e-3);
}

TEST(helix_4_reverse_twist)
{
    Session s;
    s.type({"Helix", "0,0,0", "0,0,10", "Turns", "3", "ReverseTwist", "5,0,0"});
    CHECK(s.last() && std::abs(windings(*s.last()) + 3) < 1e-3);
}

TEST(helix_5_vertical_and_6_slanted)
{
    Session s;
    s.run.start("Helix", "Vertical");
    s.type({"10,0,0", "6", "Turns", "2", "13,0,0"});
    const ON_Curve* c = s.last();
    CHECK(c && c->PointAtStart().DistanceTo(P(13, 0, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(13, 0, 6)) < 1e-9);
    // A slanted axis: every point the same distance from it.
    Session t;
    t.type({"Helix", "0,0,0", "10,0,10", "Turns", "3", "0,0,4"});
    const ON_Curve* h = t.last();
    CHECK(h != nullptr);
    if (!h) return;
    const ON_Line axis(P(0, 0, 0), P(10, 0, 10));
    double lo = 1e9, hi = 0;
    for (int i = 0; i <= 400; ++i) {
        const ON_3dPoint p = h->PointAt(h->Domain().ParameterAt(i / 400.0));
        double t0 = 0;
        axis.ClosestPointTo(p, &t0);
        const double r = p.DistanceTo(axis.PointAt(t0));
        lo = std::min(lo, r), hi = std::max(hi, r);
    }
    CHECK(std::abs(lo - std::sqrt(8.0)) < 0.001 && std::abs(hi - std::sqrt(8.0)) < 0.001);  // (0,0,4) is sqrt 8 from the axis
}

TEST(spiral_7_8_9)
{
    // Along an axis, radius 2 to 6 in 3 turns.
    Session s;
    s.type({"Spiral", "0,0,0", "0,0,10", "Turns", "3", "2,0,0", "6"});
    const ON_Curve* c = s.last();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->PointAtStart().DistanceTo(P(2, 0, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(6, 0, 10)) < 1e-9);
    for (int i = 0; i <= 200; ++i) {
        const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(i / 200.0));
        CHECK(std::abs(distToZ(p) - (2 + 4 * p.z / 10)) < 0.001);  // the radius grows evenly with the height
    }
    // Flat, radius 1 to 5 in 4 turns: in the plane, one more each turn.
    Session t;
    t.run.start("Spiral", "Flat");
    t.type({"0,0,0", "Turns", "4", "1,0,0", "5"});
    const ON_Curve* f = t.last();
    CHECK(f && std::abs(f->BoundingBox().m_max.z) < 1e-9 && std::abs(f->BoundingBox().m_min.z) < 1e-9);
    CHECK(f && f->PointAtEnd().DistanceTo(P(5, 0, 0)) < 1e-9 && std::abs(windings(*f) - 4) < 1e-3);
    // 2.25 turns: ends a quarter turn round.
    Session u;
    u.type({"Helix", "0,0,0", "0,0,9", "Turns", "2.25", "4,0,0"});
    CHECK(u.last() && u.last()->PointAtEnd().DistanceTo(P(0, 4, 9)) < 1e-9);
}

TEST(helix_11_refusals_undo_memory)
{
    Session s;
    s.type({"Helix", "0,0,0", "0,0,0"});
    CHECK(s.run.active() && s.said.find("length") != std::string::npos);
    s.type({"0,0,10", "Turns", "0"});
    CHECK(s.run.active() && s.said.find("more than 0") != std::string::npos);
    s.type({"0"});
    CHECK(s.run.active() && s.said.find("radius") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().empty());
    s.type({"Helix", "0,0,0", "0,0,10", "Turns", "7", "3"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
    s.type({"Helix", "0,0,0", "0,0,10", "3"});  // 7 turns remembered
    CHECK(s.last() && std::abs(windings(*s.last()) - 7) < 1e-3);
    // Flat with the same radius twice: refused.
    s.run.start("Spiral", "Flat");
    s.type({"0,0,0", "2", "2"});
    CHECK(s.run.active() && s.said.find("differ") != std::string::npos);
    s.run.input(dn::Input::escape());
}

TEST(helix_12_file)
{
    Session s;
    s.type({"Helix", "0,0,0", "0,0,10", "Turns", "4", "5,0,0"});
    s.type({"Helix", "20,0,0", "20,0,30", "Turns", "6", "ReverseTwist", "30,0,0"});
    s.run.start("Spiral", "Flat");
    s.type({"50,0,0", "Turns", "4", "1", "5"});
    s.type({"Spiral", "70,0,0", "70,0,10", "Turns", "3", "72,0,0", "6"});
    CHECK(s.doc.objects().size() == 4);
    const char* keep = std::getenv("DNURBS_HELIX_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_helix.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file) && back.objects().size() == 4);
    if (!keep) std::filesystem::remove(file);
}

TEST(helix_10_pipe)
{
    dn::HelixSpec s = spec(20, 5, 5, 4);
    auto c = dn::helixCurve(s);
    CHECK(c != nullptr);
    if (!c) return;
    const dn::PipeResult r = dn::makePipe(*c, {{c->PointAtStart(), 0.6}}, dn::PipeCap::Flat, 0.001);
    CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid());
}
