// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Move X+ ... and Compress / Expand along an axis, StepSize (docs/commands/axis_nudges.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/commands/AxisNudgeCommands.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::nudgeSteps() = {};  // each test from the default steps
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    ~Session() { dn::nudgeSteps() = {}; }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId box(double size)
    {
        ON_3dPoint c[8] = {P(0, 0, 0), P(size, 0, 0), P(size, size, 0), P(0, size, 0),
                           P(0, 0, size), P(size, 0, size), P(size, size, size), P(0, size, size)};
        ON_Brep* b = ON_BrepBox(c);
        const auto id = doc.add(*b);
        delete b;
        return id;
    }
    ON_BoundingBox bbox(dn::ObjectId id) const { return doc.find(id)->geometry->BoundingBox(); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }
}  // namespace

TEST(nudge_1_move_three_steps_three_undos)
{
    Session s;
    const auto id = s.box(2);
    s.doc.select(id);
    s.type({"MoveX", "MoveX", "MoveX"});
    CHECK(!s.run.active());
    CHECK(near(s.bbox(id).m_min, P(3, 0, 0)));
    CHECK(s.saidText("along CPlane X+"));
    CHECK(s.doc.undo());
    CHECK(near(s.bbox(id).m_min, P(2, 0, 0)));
    CHECK(s.doc.undo());
    CHECK(s.doc.undo());
    CHECK(near(s.bbox(id).m_min, P(0, 0, 0)));
}

TEST(nudge_2_cplane_axis_and_world_axis)
{
    Session s;
    const auto id = s.doc.add(ON_Point(P(0, 0, 0)));
    s.doc.select(id);
    ON_Plane turned = ON_xy_plane;
    turned.Rotate(ON_PI / 4, ON_3dVector::ZAxis);
    s.run.setCPlane(turned);
    s.type({"MoveX"});
    const double h = std::sqrt(0.5);
    CHECK(near(ON_Point::Cast(s.doc.find(id)->geometry.get())->point, P(h, h, 0)));
    s.type({"MoveWorldX"});
    CHECK(near(ON_Point::Cast(s.doc.find(id)->geometry.get())->point, P(1 + h, h, 0)));
    s.type({"MoveY-"});  // the turned plane's minus Y: down and to the right
    CHECK(near(ON_Point::Cast(s.doc.find(id)->geometry.get())->point, P(1 + 2 * h, 0, 0)));
}

TEST(nudge_3_only_selected_control_points)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto id = s.doc.objects().back().id;
    s.doc.clearSelection();
    s.doc.setPointsOn(id, true);
    const auto before = dn::controlPoints(*s.doc.find(id)->geometry);
    s.doc.selectPoint(id, 3);
    s.doc.selectPoint(id, 7);
    s.type({"MoveZ-"});
    const auto after = dn::controlPoints(*s.doc.find(id)->geometry);
    CHECK(after.size() == before.size());
    for (size_t i = 0; i < before.size(); ++i) {
        const ON_3dPoint want = (i == 3 || i == 7) ? before[i] - ON_3dVector(0, 0, 1) : before[i];
        CHECK(near(after[i], want, 1e-6));
    }
    CHECK(s.saidText("2 control points"));
}

TEST(nudge_4_expand_then_compress_restores)
{
    Session s;
    const auto id = s.box(10);
    s.doc.select(id);
    s.type({"ExpandalongZ"});
    ON_BoundingBox b = s.bbox(id);
    CHECK(std::abs(b.m_max.z - b.m_min.z - 11) < 1e-6);
    CHECK(near(b.Center(), P(5, 5, 5), 1e-6));
    CHECK(std::abs(b.m_max.x - b.m_min.x - 10) < 1e-6);
    s.type({"CompressalongZ"});
    b = s.bbox(id);
    CHECK(std::abs(b.m_max.z - b.m_min.z - 10) < 1e-6);
    CHECK(near(b.Center(), P(5, 5, 5), 1e-6));
    const auto* brep = ON_Brep::Cast(s.doc.find(id)->geometry.get());
    CHECK(brep && brep->IsValid() && brep->IsSolid());
    // The world's axes on the right button.
    s.type({"ExpandalongWorldX"});
    b = s.bbox(id);
    CHECK(std::abs(b.m_max.x - b.m_min.x - 11) < 1e-6 && near(b.Center(), P(5, 5, 5), 1e-6));
}

TEST(nudge_5_step_size)
{
    Session s;
    const auto id = s.box(10);
    s.doc.select(id);
    s.type({"StepSize", "0.5", "50%"});
    CHECK(!s.run.active());
    CHECK(dn::nudgeSteps().distance == 0.5 && dn::nudgeSteps().percent == 50);
    s.type({"MoveY"});
    CHECK(near(s.bbox(id).m_min, P(0, 0.5, 0), 1e-6));
    s.type({"ExpandalongX"});
    const ON_BoundingBox b = s.bbox(id);
    CHECK(std::abs(b.m_max.x - b.m_min.x - 15) < 1e-6);
    // Enter keeps a step as it is; a bad number is refused.
    s.type({"StepSize", "", "abc", "20"});
    CHECK(!s.run.active() && dn::nudgeSteps().distance == 0.5 && dn::nudgeSteps().percent == 20);
    // The window is told, to keep them.
    double kept = 0;
    dn::onNudgeStepsChanged() = [&](const dn::NudgeSteps& n) { kept = n.distance; };
    s.type({"StepSize", "2", ""});
    dn::onNudgeStepsChanged() = nullptr;
    CHECK(kept == 2);
}

TEST(nudge_6_nothing_selected)
{
    Session s;
    const auto id = s.box(10);
    for (const char* c : {"MoveX", "MoveWorldZ-", "CompressalongY", "ExpandalongWorldZ"}) {
        s.said.clear();
        s.type({c});
        CHECK(!s.run.active() && s.saidText("Select objects or control points first"));
    }
    CHECK(near(s.bbox(id).m_min, P(0, 0, 0)) && !s.doc.canUndo());
}
