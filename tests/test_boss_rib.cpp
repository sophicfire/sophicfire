// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Boss, Rib, MirrorHole (docs/commands/solid_boss_rib.md, section 5).
#include <cmath>
#include <string>

#include "core/Boolean.h"
#include "core/BossRib.h"
#include "core/CommandRunner.h"
#include "core/Hole.h"
#include "core/Measure.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(ON_3dPoint a, ON_3dPoint b)
{
    ON_3dPoint c[8] = {P(a.x, a.y, a.z), P(b.x, a.y, a.z), P(b.x, b.y, a.z), P(a.x, b.y, a.z),
                       P(a.x, a.y, b.z), P(b.x, a.y, b.z), P(b.x, b.y, b.z), P(a.x, b.y, b.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// A box 20 x 20 x 10 open at the top, its walls and floor 2 thick.
ON_Brep cup()
{
    auto outer = box(P(0, 0, 0), P(20, 20, 10));
    auto inner = box(P(2, 2, 2), P(18, 18, 12));
    dn::BooleanResult r = dn::booleanSolids(*outer, *inner, dn::BooleanOp::Difference, 0.001);
    return r.breps.size() == 1 ? *r.breps[0] : ON_Brep();
}

const double cupVolume = 20 * 20 * 10 - 16 * 16 * 8;

double volumeOf(const ON_Brep& b) { return dn::brepVolume(b).value; }

const ON_Brep* brepIn(dn::Document& doc, dn::ObjectId id) { return ON_Brep::Cast(doc.find(id)->geometry.get()); }

}  // namespace

TEST(boss_rib_1_boss_to_floor)
{
    const ON_Brep c = cup();
    CHECK(c.IsSolid());
    CHECK(std::abs(volumeOf(c) - cupVolume) < 0.01);
    ON_ArcCurve circle(ON_Circle(ON_Plane(P(10, 10, 8), ON_3dVector::ZAxis), 2));
    // Towards the solid: down (the top is open).
    const ON_3dVector dir = dn::bossDirection(c, circle, 0.001);
    CHECK(dir.IsValid() && dir.z < -0.99);
    dn::BossRibResult r = dn::makeBoss(c, circle, {}, 0.001);
    CHECK(r.brep && r.brep->IsSolid());
    if (r.brep) {
        // The post from the circle (z 8) down to the floor (z 2), one solid.
        CHECK(std::abs(volumeOf(*r.brep) - (cupVolume + ON_PI * 4 * 6)) < 0.05);
        CHECK(dn::insideSolid(*r.brep, P(10, 10, 5)) && !dn::insideSolid(*r.brep, P(10, 10, 8.5)));
    }
}

TEST(boss_rib_2_boss_distance_draft)
{
    const ON_Brep c = cup();
    ON_ArcCurve circle(ON_Circle(ON_Plane(P(10, 10, 9), ON_3dVector::ZAxis), 2));
    dn::BossOptions o;
    o.mode = dn::BossMode::Distance;
    o.distance = 5;
    o.draft = 2;
    dn::BossRibResult r = dn::makeBoss(c, circle, o, 0.001);
    CHECK(r.brep && r.brep->IsSolid());
    if (!r.brep) return;
    // 5 high above the floor (z 2 to 7), the circle at the top, wider at the foot by 5 tan 2°.
    const double r1 = 2, r2 = 2 + 5 * std::tan(2 * ON_PI / 180);
    const double frustum = ON_PI * 5 / 3 * (r1 * r1 + r1 * r2 + r2 * r2);
    CHECK(std::abs(volumeOf(*r.brep) - (cupVolume + frustum)) < 0.05);
    CHECK(dn::insideSolid(*r.brep, P(10, 10, 6.9)) && !dn::insideSolid(*r.brep, P(10, 10, 7.1)));
    // The side leans: at the foot a point 2.1 out is in the boss, at the top it is not.
    CHECK(dn::insideSolid(*r.brep, P(12.1, 10, 2.2)) && !dn::insideSolid(*r.brep, P(12.1, 10, 6.8)));
}

TEST(boss_rib_3_rib_between_walls)
{
    const ON_Brep c = cup();
    ON_LineCurve line(P(5, 10, 6), P(15, 10, 6));
    dn::RibOptions o;
    o.thickness = 1;
    dn::BossRibResult r = dn::makeRib(c, line, o, ON_xy_plane, 0.001);
    CHECK(r.brep && r.brep->IsSolid());
    if (!r.brep) return;
    // A rib 1 thick, from wall to wall (x 2 to 18), from the floor (z 2) up to the line (z 6), in the middle of the line.
    CHECK(std::abs(volumeOf(*r.brep) - (cupVolume + 16 * 1 * 4)) < 0.05);
    CHECK(dn::insideSolid(*r.brep, P(2.2, 10.4, 5.8)) && dn::insideSolid(*r.brep, P(17.8, 9.6, 2.2)));
    CHECK(!dn::insideSolid(*r.brep, P(10, 10.6, 4)) && !dn::insideSolid(*r.brep, P(10, 10, 6.2)));
    // Offset=Side: all of it to the line's left (+y).
    o.offset = dn::RibOffset::Side;
    dn::BossRibResult s = dn::makeRib(c, line, o, ON_xy_plane, 0.001);
    CHECK(s.brep && dn::insideSolid(*s.brep, P(10, 10.8, 4)) && !dn::insideSolid(*s.brep, P(10, 9.8, 4)));
    // Direction=Plane: a line across the cup high up, the rib grows down in the line's own (vertical) plane.
    ON_LineCurve high(P(5, 10, 6), P(15, 10, 6));
    o.offset = dn::RibOffset::Center;
    o.direction = dn::RibDirection::Plane;
    ON_Plane xz(P(0, 10, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis);  // a construction plane standing up
    dn::BossRibResult p = dn::makeRib(c, high, o, xz, 0.001);
    CHECK(p.brep && p.brep->IsSolid());
    if (p.brep) CHECK(std::abs(volumeOf(*p.brep) - (cupVolume + 16 * 1 * 4)) < 0.05);
}

TEST(boss_rib_4_out_of_reach)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const ON_Brep c = cup();
    const auto solid = doc.add(c);
    const auto curve = doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(40, 40, 5), ON_3dVector::ZAxis), 2)));
    run.typed("Boss");
    run.input(dn::Input::pickedCurve(curve, P(42, 40, 5)));
    run.input(dn::Input::pickedFace(solid, 0, P(10, 10, 0)));
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("The boss does not reach the solid.") != std::string::npos);
    CHECK(std::abs(volumeOf(*brepIn(doc, solid)) - cupVolume) < 0.01);
    // A rib whose curve points nowhere near.
    said.clear();
    const auto far = doc.add(ON_LineCurve(P(40, 40, 5), P(50, 40, 5)));
    run.typed("Rib");
    run.input(dn::Input::pickedCurve(far, P(45, 40, 5)));
    run.input(dn::Input::pickedFace(solid, 0, P(10, 10, 0)));
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("The rib does not reach the solid.") != std::string::npos);
    CHECK(std::abs(volumeOf(*brepIn(doc, solid)) - cupVolume) < 0.01);
}

TEST(boss_rib_5_mirror_hole)
{
    auto b = box(P(-10, -5, 0), P(10, 5, 5));
    dn::HoleResult h = dn::roundHole(*b, P(5, 2, 5), -ON_3dVector::ZAxis, 2, 0, 0.001);
    CHECK(h.brep && h.brep->IsSolid());
    if (!h.brep) return;
    int wall = -1;
    for (int f = 0; f < h.brep->m_F.Count() && wall < 0; ++f) {
        std::string why;
        ON_Plane pl;
        if (!h.brep->m_F[f].IsPlanar(&pl, 0.001) && dn::holeEdgeOfFace(*h.brep, f, 0.001, why) >= 0) wall = f;
    }
    CHECK(wall >= 0);
    // By command: the wall clicked, then the construction plane's X axis as the mirror.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(*h.brep);
    run.typed("MirrorHole");
    run.input(dn::Input::pickedFace(id, wall, P(4, 2, 2.5)));
    CHECK(run.active() && run.prompt().options.size() == 2);
    run.typed("XAxis");
    CHECK(!run.active() && said.find("Hole mirrored.") != std::string::npos);
    const ON_Brep* m = brepIn(doc, id);
    CHECK(m->IsSolid());
    CHECK(std::abs(volumeOf(*m) - (20 * 10 * 5 - 2 * ON_PI * 5)) < 0.05);
    CHECK(!dn::insideSolid(*m, P(5, -2, 2.5)) && !dn::insideSolid(*m, P(5, 2, 2.5)) && dn::insideSolid(*m, P(5, 0, 2.5)));
    // By two points: the plane x = 0 standing up.
    run.typed("Undo");
    run.typed("MirrorHole");
    run.input(dn::Input::pickedFace(id, wall, P(4, 2, 2.5)));
    run.input(dn::Input::picked(P(0, -3, 0)));
    run.input(dn::Input::picked(P(0, 3, 0)));
    CHECK(!dn::insideSolid(*brepIn(doc, id), P(-5, 2, 2.5)));
    // A face that is not a hole's wall is refused.
    run.typed("Undo");
    said.clear();
    run.typed("MirrorHole");
    run.input(dn::Input::pickedFace(id, 0, P(0, 0, 0)));
    CHECK(run.active() && said.size() > 1);
    run.input(dn::Input::escape());
}

TEST(boss_rib_6_undo_one_step)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto solid = doc.add(cup());
    const auto curve = doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(10, 10, 8), ON_3dVector::ZAxis), 2)));
    const auto line = doc.add(ON_LineCurve(P(5, 6, 6), P(15, 6, 6)));
    run.typed("Boss");
    CHECK(run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(curve, P(12, 10, 8)));
    CHECK(run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(solid, 0, P(10, 10, 0)));
    CHECK(run.promptLine().find("Mode=ToBoundary") != std::string::npos);
    run.input(dn::Input::enter());
    const double withBoss = volumeOf(*brepIn(doc, solid));
    CHECK(std::abs(withBoss - (cupVolume + ON_PI * 4 * 6)) < 0.05);
    run.typed("Rib");
    run.input(dn::Input::pickedCurve(line, P(10, 6, 6)));
    run.input(dn::Input::pickedFace(solid, 0, P(10, 10, 0)));
    CHECK(run.promptLine().find("Offset=Center") != std::string::npos);
    run.typed("Thickness");
    run.typed("1");
    run.input(dn::Input::enter());
    CHECK(std::abs(volumeOf(*brepIn(doc, solid)) - (withBoss + 64)) < 0.05);
    run.typed("Undo");
    CHECK(std::abs(volumeOf(*brepIn(doc, solid)) - withBoss) < 0.05);
    run.typed("Undo");
    CHECK(std::abs(volumeOf(*brepIn(doc, solid)) - cupVolume) < 0.01);
    CHECK(doc.objects().size() == 3);
}
