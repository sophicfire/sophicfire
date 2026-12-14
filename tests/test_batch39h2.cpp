// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39H2 (docs/commands/batch39_plan.md): ExtrudeSubD pushed in (a negative distance) makes a recess with a rim
// (inset first, Inset=Auto), warns of a knife-edge rim (Inset=0, zero thickness) and of points passing through the far
// side (self-intersecting); Mode=Region keeps faces that meet only at a corner point apart and says how many regions;
// SplitAngle splits a region where its faces turn sharply.
#include <cmath>
#include <functional>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

struct Session39h2 {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session39h2()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId box(int n)
    {
        dn::SubDFaceCounts c;
        c.x = c.y = c.z = n;
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = c;
        type({"SubDBox", "0,0,0", "4,4,0", "4"});
        return doc.objects().back().id;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    int pickFaces(dn::ObjectId id, const std::function<bool(const ON_3dPoint&, const ON_3dVector&)>& take)
    {
        const ON_SubD* s = subd(id);
        const dn::SubDNet net = dn::subdNet(*s);
        const dn::SubDIndex x = dn::subdIndex(*s);
        int n = 0;
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (take(net.center(int(f)), net.normal(int(f)))) doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[f]}), ++n;
        return n;
    }
    bool saidHas(const std::string& t) const { return said.find(t) != std::string::npos; }
};

bool up(const ON_3dVector& n) { return n.z > 0.9; }

}  // namespace

TEST(subd39h2_push_in_makes_a_recess_with_a_rim)
{
    Session39h2 s;
    const dn::ObjectId id = s.box(2);
    CHECK(s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return up(n); }) == 4);
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "-2"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid());
    // 24 faces, a ring of 8 (the inset) and 8 walls down into the recess.
    CHECK(sd && sd->FaceCount() == 24 + 8 + 8);
    CHECK(s.saidHas("1 region"));
    CHECK(s.saidHas("pushed in 2: a recess with a rim 0.4 wide"));  // Auto: a fifth of the faces' side (2)
    CHECK(!s.saidHas("Warning"));
    // The recess floor at z 2, its edge 0.4 in from the box's sides; nothing else moved below z 4 at the sides.
    const dn::SubDNet net = dn::subdNet(*sd);
    int floor = 0;
    for (const auto& p : net.pts)
        if (std::abs(p.z - 2) < 1e-9 && p.x > 1e-9 && p.x < 4 - 1e-9 && p.y > 1e-9 && p.y < 4 - 1e-9) {  // not the sides' middle row
            ++floor;
            CHECK(p.x > 0.4 - 1e-9 && p.x < 3.6 + 1e-9 && p.y > 0.4 - 1e-9 && p.y < 3.6 + 1e-9);
        }
    CHECK(floor == 9);
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 24);
}

TEST(subd39h2_push_in_warns_of_zero_thickness_and_crossing)
{
    Session39h2 s;
    const dn::ObjectId id = s.box(2);
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return up(n); });
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "Inset=0", "-2"});
    CHECK(s.saidHas("Warning: pushed in with no inset"));
    CHECK(s.saidHas("zero thickness"));
    CHECK(s.subd(id)->FaceCount() == 24 + 8);
    s.doc.undo();
    // Deeper than the box (4): the floor passes through the bottom.
    s.doc.setSubDParts({});
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return up(n); });
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "-6"});
    CHECK(s.saidHas("self-intersecting"));
    CHECK(s.saidHas("the nearest is 4 away"));
    s.doc.undo();
    // Out again (a positive distance): no inset, no warning.
    s.doc.setSubDParts({});
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return up(n); });
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "2"});
    CHECK(!s.saidHas("Warning") && !s.saidHas("inset"));
    CHECK(s.subd(id)->FaceCount() == 24 + 8);
}

TEST(subd39h2_corner_only_faces_go_separately)
{
    Session39h2 s;
    const dn::ObjectId id = s.box(2);
    // Two top faces that touch only at the top's middle point.
    CHECK(s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) {
              return up(n) && ((c.x < 2 && c.y < 2) || (c.x > 2 && c.y > 2));
          }) == 2);
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "1"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid());
    CHECK(sd && sd->FaceCount() == 24 + 8);  // each its own four walls, not one ring of six round both
    CHECK(s.saidHas("2 regions"));
    CHECK(s.saidHas("1 pair meets only at a corner point, extruded separately"));
    // The middle point stays on the top (both blocks keep their own corner there, at z 5).
    const dn::SubDNet net = dn::subdNet(*sd);
    int atMiddleTop = 0, atMiddleRaised = 0;
    for (const auto& p : net.pts) {
        if (p.DistanceTo(ON_3dPoint(2, 2, 4)) < 1e-9) ++atMiddleTop;
        if (p.DistanceTo(ON_3dPoint(2, 2, 5)) < 1e-9) ++atMiddleRaised;
    }
    CHECK(atMiddleTop == 1 && atMiddleRaised == 2);
}

TEST(subd39h2_split_angle_splits_round_a_corner)
{
    Session39h2 s;
    const dn::ObjectId id = s.box(2);
    // The upper faces on +x and +y: joined at the box's vertical edge, turning 90 degrees there.
    auto pick = [&] {
        s.doc.setSubDParts({});
        return s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return c.z > 2 && (n.x > 0.9 || n.y > 0.9); });
    };
    CHECK(pick() == 4);
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "1"});
    CHECK(s.saidHas("1 region"));
    CHECK(s.subd(id)->FaceCount() == 24 + 10);  // one collar round the corner
    s.doc.undo();
    CHECK(pick() == 4);
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "SplitAngle=45", "1"});
    CHECK(s.saidHas("2 regions") && s.saidHas("split where they turn more than 45 degrees"));
    CHECK(s.subd(id)->IsValid() && s.subd(id)->FaceCount() == 24 + 12);  // two wings, six walls each
}

TEST(subd39h2_inset_region_and_ray)
{
    // A flat 2 x 1 strip of faces inset by 0.25: the rim moves in, the middle edge's points too (along the rim).
    dn::SubDNet net;
    net.pts = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(2, 1, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)};
    net.faces = {{0, 1, 4, 5}, {1, 2, 3, 4}};
    std::string note;
    const auto ring = dn::insetRegion(net, {0, 1}, 0.25, &note);
    CHECK(ring.size() == 6 && note.empty());
    CHECK(net.faces[0][0] != 0 && net.pts[size_t(net.faces[0][0])].DistanceTo(ON_3dPoint(0.25, 0.25, 0)) < 1e-9);
    CHECK(net.pts[size_t(net.faces[0][1])].DistanceTo(ON_3dPoint(1, 0.25, 0)) < 1e-9);
    // Too wide: the faces turn over, and it says so.
    dn::SubDNet net2;
    net2.pts = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)};
    net2.faces = {{0, 1, 2, 3}};
    dn::insetRegion(net2, {0}, 0.8, &note);
    CHECK(note.find("wider than the faces allow") != std::string::npos);
    // The ray from above the strip straight down meets it at 3.
    dn::SubDNet net3;
    net3.pts = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)};
    net3.faces = {{0, 1, 2, 3}};
    CHECK(std::abs(dn::netRayHit(net3, ON_3dPoint(0.5, 0.5, 3), -ON_3dVector::ZAxis, {}) - 3) < 1e-9);
    CHECK(dn::netRayHit(net3, ON_3dPoint(0.5, 0.5, 3), ON_3dVector::ZAxis, {}) < 0);
}
