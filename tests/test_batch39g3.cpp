// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39G3 (docs/commands/batch39_plan.md §39G): plan, part selection and a twisting array.
//   where     "centre": {"z": 300} picks a SubD cylinder's side faces round that height ("z": 300 takes faces lying in
//             the plane, every corner on it); a condition that picks nothing names the nearest parts
//   options   an option no prompt offered is said "not used" with the options the command's prompts did offer
//   array     ArrayLinear Twist / Scale / ScaleAlong: each copy turned and scaled once more than the last about the axis
//             through the first reference point, in one command and one undo step
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/SubDRegions.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidSomething(const std::string& part) const
    {
        for (const auto& s : said)
            if (s.find(part) != std::string::npos) return true;
        return false;
    }
};

dn::json::Value J(const std::string& text) { return *dn::json::parse(text); }

}  // namespace

// A SubD cylinder 600 high, 2 faces up: the side faces' centres sit at z = 150 and 450, the ring of points at 300.
// "z": 300 takes the faces lying in that plane (none); "centre" takes the faces round that height.
TEST(batch39g3_where_centre)
{
    Session s;
    CHECK(s.line("SubDCylinder AroundFaces=6 VerticalFaces=2 Caps=Yes 0,0,0 200 600"));
    const dn::Object& o = s.doc.objects().back();
    const auto t = dn::partTopo(o);
    CHECK(t.has_value());
    if (!t) return;
    // The control net's side faces' centres.
    std::vector<double> zs;
    for (int f = 0; f < t->count(dn::PartKind::Face); ++f) zs.push_back(t->centre(dn::PartKind::Face, f).z);
    std::string why;
    const auto onPlane = dn::partsWhere(*t, dn::PartKind::Face, J(R"({"z": 300})"), &why);
    CHECK(onPlane && onPlane->empty());
    const auto byCentre = dn::partsWhere(*t, dn::PartKind::Face, J(R"({"centre": {"z": 150}})"), &why);
    CHECK(byCentre && byCentre->size() == 6);
    const auto upper = dn::partsWhere(*t, dn::PartKind::Face, J(R"({"center": {"z": 450}})"), &why);
    CHECK(upper && upper->size() == 6);
    // With another key: the +x half of the lower ring.
    const auto half = dn::partsWhere(*t, dn::PartKind::Face, J(R"({"centre": {"z": 150}, "side": "+x"})"), &why);
    CHECK(half && !half->empty() && half->size() < 6);
    // A wrong form is refused with how to write it.
    CHECK(!dn::partsWhere(*t, dn::PartKind::Face, J(R"({"centre": 300})"), &why));
    CHECK(why.find("centre is {\"z\": 300}") != std::string::npos);
    // Nothing on z = 300: the nearest faces are named, with where they are and a hint for faces across the plane.
    const std::string near = dn::partsWhereNearest(*t, dn::PartKind::Face, J(R"({"z": 300})"));
    std::printf("  nearest: %s\n", near.c_str());
    CHECK(near.rfind("Nearest faces:", 0) == 0);
    CHECK(near.find("centre (") != std::string::npos);
    // Nothing near z = 150's ring lies on z = 300, and the side faces cross 300 only when 2 faces up span it: here
    // the faces span 0-300 and 300-600, so none crosses (their corners touch the plane).
    const std::string nearMid = dn::partsWhereNearest(*t, dn::PartKind::Face, J(R"({"z": 150})"));
    std::printf("  nearest z=150: %s\n", nearMid.c_str());
    CHECK(nearMid.find("have their centre on it") != std::string::npos);
    CHECK(nearMid.find(R"(where={"centre": {"z": 150}})") != std::string::npos);
    // A condition with no place to be near says nothing more.
    CHECK(dn::partsWhereNearest(*t, dn::PartKind::Face, J(R"({"boundary": true})")).empty());
}

// "Cylinder Direction=X": no prompt offers Direction; the answer says so with the options it does take (Axis).
TEST(batch39g3_option_not_used_names_offered)
{
    Session s;
    CHECK(s.line("Cylinder Direction=X 0,0,0 10 40"));
    CHECK(s.saidSomething("option Direction=X was not used (its options:"));
    CHECK(s.saidSomething("Axis"));
    // Axis=X is the one that lays it along X.
    CHECK(s.line("Cylinder Axis=X 0,0,0 10 40"));
    const ON_BoundingBox b = s.doc.objects().back().geometry->BoundingBox();
    CHECK(std::abs(b.Diagonal().x - 40) < 1e-6 && std::abs(b.Diagonal().z - 20) < 1e-6);
    CHECK(!s.saidSomething("not used"));
}

// A twisting tower: 20 plates, each 4.5 degrees and 0.98 times the last, 300 up; one command, one undo step.
TEST(batch39g3_array_linear_twist_scale)
{
    Session s;
    CHECK(s.line("Box 0,0,0 2000,1000,0 200"));
    s.doc.setSelection({s.doc.objects().back().id});
    const size_t undoBefore = s.doc.undoCount();
    CHECK(s.line("ArrayLinear Twist=4.5 Scale=0.98 20 1000,500,0 1000,500,300"));
    CHECK(s.doc.objects().size() == 20);
    CHECK(s.doc.undoCount() == undoBefore + 1);
    CHECK(s.saidSomething("19 copies made. Each turned 4.5 degrees and scaled 0.98 across the axis"));
    // The last copy (k = 19): turned 85.5 degrees about the axis x=1000, y=500, plan scaled 0.98^19, at 19 x 300 up,
    // still 200 thick (ScaleAlong=No).
    const dn::Object& last = s.doc.objects().back();
    const ON_BoundingBox b = last.geometry->BoundingBox();
    const double k = std::pow(0.98, 19), a = 85.5 * ON_PI / 180;
    const double w = k * (2000 * std::abs(std::cos(a)) + 1000 * std::abs(std::sin(a)));
    const double d = k * (2000 * std::abs(std::sin(a)) + 1000 * std::abs(std::cos(a)));
    std::printf("  last copy: %g x %g x %g at z %g (expected %g x %g x 200 at 5700)\n", b.Diagonal().x, b.Diagonal().y,
                b.Diagonal().z, b.m_min.z, w, d);
    CHECK(std::abs(b.Diagonal().x - w) < 0.5 && std::abs(b.Diagonal().y - d) < 0.5);
    CHECK(std::abs(b.Diagonal().z - 200) < 1e-6 && std::abs(b.m_min.z - 5700) < 1e-6);
    CHECK(std::abs(b.Center().x - 1000) < 1e-6 && std::abs(b.Center().y - 500) < 1e-6);
    // Every copy is still a closed solid.
    for (const auto& o : s.doc.objects()) {
        const auto* br = ON_Brep::Cast(o.geometry.get());
        CHECK(br && br->IsSolid() && br->IsValid());
    }
    // One undo takes every copy back.
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().size() == 1);
}

// A spiral stair: one tread off the axis, 15 degrees and 180 up each; ScaleAlong=Yes scales along the axis too; plain
// ArrayLinear is as before (no twist, no scale).
TEST(batch39g3_array_linear_stair_and_plain)
{
    Session s;
    CHECK(s.line("Box 200,-100,0 1000,100,0 40"));
    s.doc.setSelection({s.doc.objects().back().id});
    CHECK(s.line("ArrayLinear Twist=15 12 0,0,0 0,0,180"));
    CHECK(s.doc.objects().size() == 12);
    // Copy 6 is turned 90 degrees: along +y.
    const ON_BoundingBox b6 = s.doc.objects()[6].geometry->BoundingBox();
    CHECK(std::abs(b6.m_min.y - 200) < 1e-6 && std::abs(b6.m_max.y - 1000) < 1e-6 && std::abs(b6.m_min.z - 1080) < 1e-6);

    Session u;
    CHECK(u.line("Box -100,-100,0 100,100,0 100"));
    u.doc.setSelection({u.doc.objects().back().id});
    CHECK(u.line("ArrayLinear Scale=0.5 ScaleAlong=Yes 3 0,0,0 0,0,200"));
    CHECK(u.doc.objects().size() == 3);
    const ON_BoundingBox b2 = u.doc.objects()[2].geometry->BoundingBox();
    CHECK(std::abs(b2.Diagonal().x - 50) < 1e-6 && std::abs(b2.Diagonal().z - 25) < 1e-6 && std::abs(b2.m_min.z - 400) < 1e-6);

    Session p;
    CHECK(p.line("Box 0,0,0 5,5,0 5"));
    p.doc.setSelection({p.doc.objects().back().id});
    CHECK(p.line("ArrayLinear 4 0,0,0 10,0,5"));
    CHECK(p.doc.objects().size() == 4);
    const ON_BoundingBox b3 = p.doc.objects()[3].geometry->BoundingBox();
    CHECK(std::abs(b3.m_min.x - 30) < 1e-6 && std::abs(b3.m_min.z - 15) < 1e-6 && std::abs(b3.Diagonal().x - 5) < 1e-6);
    CHECK(!p.saidSomething("turned"));
    // A twist typed at the count's prompt, as a user would: the name, then its value.
    Session q;
    CHECK(q.line("Box 0,0,0 10,10,0 2"));
    q.doc.setSelection({q.doc.objects().back().id});
    q.run.typed("ArrayLinear");
    q.run.typed("Twist");
    q.run.typed("90");
    q.run.typed("2");
    q.run.typed("0,0,0");
    q.run.typed("0,0,10");
    CHECK(q.doc.objects().size() == 2);
    const ON_BoundingBox b4 = q.doc.objects()[1].geometry->BoundingBox();
    CHECK(std::abs(b4.m_min.x + 10) < 1e-6 && std::abs(b4.m_max.y - 10) < 1e-6);
}
