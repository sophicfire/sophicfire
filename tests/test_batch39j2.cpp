// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39J2 (docs/commands/batch39_plan.md): SubD sockets really open and counted (openings: open rims and recess
// mouths), several picked regions scaled each about its own centre (Scale Individual=Yes, one undo step), clearance
// between a SubD and a ball measured on the SubD's smooth surface, the node and socket built on 39H2's inset, and
// InsertEdge cutting picked edges at a height.
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/ModelCheck.h"
#include "core/Openings.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

struct Session39j2 {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session39j2()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId box(int nx, int ny, int nz, const char* a, const char* b, const char* h)
    {
        dn::SubDFaceCounts c;
        c.x = nx, c.y = ny, c.z = nz;
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = c;
        type({"SubDBox", a, b, h});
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
    // A block 60 x 60 x 20 with three arms pulled out 30 (+x, -x, +y), their end faces left picked.
    dn::ObjectId threeArms()
    {
        const dn::ObjectId id = box(3, 3, 1, "-30,-30,0", "30,30,0", "20");
        doc.setSelection({});  // only the parts picked (as select_parts leaves it)
        pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) {
            return (std::abs(n.x) > 0.9 && std::abs(c.y) < 1) || (n.y > 0.9 && std::abs(c.x) < 1);
        });
        type({"ExtrudeSubD", "Mode=Region", "30"});
        return id;
    }
};

// The middles of the picked faces' control points, by arm (+x, -x, +y).
ON_3dPoint armEnd(const dn::SubDNet& net, int arm)
{
    ON_BoundingBox box;
    for (const auto& p : net.pts) {
        const bool on = arm == 0 ? p.x > 59 : arm == 1 ? p.x < -59 : p.y > 59;
        if (on) box.Set(p, box.IsValid());
    }
    return box.IsValid() ? box.Center() : ON_3dPoint::UnsetPoint;
}

ON_BoundingBox armBox(const dn::SubDNet& net, int arm)
{
    ON_BoundingBox box;
    for (const auto& p : net.pts) {
        const bool on = arm == 0 ? p.x > 59 : arm == 1 ? p.x < -59 : p.y > 59;
        if (on) box.Set(p, box.IsValid());
    }
    return box;
}

}  // namespace

TEST(subd39j2_openings_count_recesses_and_rims)
{
    Session39j2 s;
    const dn::ObjectId id = s.box(2, 2, 2, "0,0,0", "4,4,0", "4");
    // A plain closed box: no openings.
    dn::OpeningsReport r = dn::openingsOf(*s.subd(id));
    CHECK(r.measured && r.count() == 0 && r.rims.empty() && r.recesses.empty() && r.through == 0);
    // Its top pushed in 2 with a rim: one recess mouth, about 2.4 wide (4 less the rims), not an open rim.
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return n.z > 0.9; });
    s.type({"ExtrudeSubD", "Mode=Region", "-2"});
    r = dn::openingsOf(*s.subd(id));
    CHECK(r.count() == 1 && r.recesses.size() == 1 && r.rims.empty());
    if (!r.recesses.empty()) {
        CHECK(r.recesses[0].axis.z > 0.9);
        CHECK(r.recesses[0].width > 1 && r.recesses[0].width < 4);
    }
    CHECK(r.text().find("1 opening: 1 recess mouth") == 0);
    // Through: the floor taken out: an open rim instead.
    s.doc.undo();
    dn::SubDNet net = dn::subdNet(*s.subd(id));
    std::vector<int> top;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (net.normal(int(f)).z > 0.9) top.push_back(int(f));
    dn::FaceExtrudeReport rep;
    std::string why;
    CHECK(dn::socketFaces(net, top, 0.4, 2, true, rep, why));
    auto made = dn::subdOfNet(net, s.subd(id));
    CHECK(made && made->IsValid());
    if (made) {
        r = dn::openingsOf(*made);
        CHECK(r.rims.size() == 1 && r.count() == 1);
        if (!r.rims.empty()) CHECK(r.rims[0].across > 1 && r.rims[0].across < 4);
    }
}

TEST(subd39j2_three_sockets_counted_three)
{
    Session39j2 s;
    const dn::ObjectId id = s.threeArms();
    // The new ends are still picked: three sockets at once, a wall 3, 12 deep.
    s.said.clear();
    s.type({"ExtrudeSubD", "Mode=Region", "Inset=3", "-12"});
    CHECK(s.saidHas("3 regions"));
    CHECK(s.saidHas("a recess with a rim 3 wide"));
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid());
    const dn::OpeningsReport r = dn::openingsOf(*sd);
    CHECK(r.recesses.size() == 3 && r.rims.empty() && r.count() == 3);
    // check counts them too (its own row, with ids given).
    dn::CheckRequest q;
    q.ids = {id};
    const dn::Info a = dn::runChecks(s.doc, q);
    CHECK(a.json().find("\"check\":\"openings\"") != std::string::npos);
    CHECK(a.json().find("\"count\":3") != std::string::npos);
    // socketFaces on the three ends with wall 0: the ends left open, three open rims.
    s.doc.undo();
    dn::SubDNet net = dn::subdNet(*s.subd(id));
    std::vector<int> ends;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dPoint c = net.center(int(f));
        if (c.x > 59 || c.x < -59 || c.y > 59) ends.push_back(int(f));
    }
    CHECK(ends.size() == 3);
    dn::FaceExtrudeReport rep;
    std::string why;
    CHECK(dn::socketFaces(net, ends, 0, 0, false, rep, why));
    auto made = dn::subdOfNet(net, s.subd(id));
    CHECK(made && dn::openingsOf(*made).rims.size() == 3);
}

TEST(subd39j2_scale_individual_each_about_its_own_centre)
{
    Session39j2 s;
    const dn::ObjectId id = s.threeArms();
    const dn::SubDNet before = dn::subdNet(*s.subd(id));
    ON_3dPoint centres[3];
    ON_BoundingBox boxes[3];
    for (int k = 0; k < 3; ++k) centres[k] = armEnd(before, k), boxes[k] = armBox(before, k);
    const int facesBefore = int(s.subd(id)->FaceCount());
    s.said.clear();
    s.type({"Scale", "Individual=Yes", "", "1.5"});
    CHECK(s.saidHas("3 parts each scaled about its own centre"));
    const dn::SubDNet after = dn::subdNet(*s.subd(id));
    for (int k = 0; k < 3; ++k) {
        CHECK(armEnd(after, k).DistanceTo(centres[k]) < 1e-6);
        const ON_3dVector a = boxes[k].Diagonal(), b = armBox(after, k).Diagonal();
        CHECK(std::abs(b.Length() - 1.5 * a.Length()) < 1e-6);
    }
    CHECK(int(s.subd(id)->FaceCount()) == facesBefore);
    // One undo step takes it back.
    CHECK(s.doc.undo());
    const dn::SubDNet back = dn::subdNet(*s.subd(id));
    for (int k = 0; k < 3; ++k) CHECK(std::abs(armBox(back, k).Diagonal().Length() - boxes[k].Diagonal().Length()) < 1e-9);
    // Without Individual the same factor about one origin moves the ends apart.
    s.type({"Scale", "0,0,10", "1.5"});
    const dn::SubDNet one = dn::subdNet(*s.subd(id));
    CHECK(armEnd(one, 0).DistanceTo(centres[0]) > 10);
}

TEST(subd39j2_clearance_on_the_limit_surface)
{
    Session39j2 s;
    const dn::ObjectId id = s.box(2, 2, 2, "-10,-10,0", "10,10,0", "20");
    s.type({"Sphere", "0,0,40", "5"});
    const dn::ObjectId ball = s.doc.objects().back().id;
    dn::CheckRequest q;
    q.ids = {id};
    q.against = {ball};
    q.checks = {"clearance"};
    const dn::Info a = dn::runChecks(s.doc, q);
    const std::string j = a.json();
    CHECK(j.find("not measured") == std::string::npos);
    CHECK(j.find("smooth (limit) surface") != std::string::npos);
    // The limit surface's top, from a fine mesh of it: the distance is the ball's bottom (35) less that.
    const ON_Mesh fine = dn::subdSurfaceMesh(*s.subd(id), 5);
    double best = 1e300;
    for (int i = 0; i < fine.VertexCount(); ++i) best = std::min(best, ON_3dPoint(fine.Vertex(i)).DistanceTo(ON_3dPoint(0, 0, 40)) - 5);
    const dn::Info* rows = a.get("results");
    double got = -1;
    if (rows)
        for (const auto& r : rows->list)
            if (const dn::Info* d = r.get("distance"); d && d->kind == dn::Info::Kind::Number) got = d->number;
    CHECK(got > 0 && std::abs(got - best) < 0.01 * best);
}

TEST(subd39j2_node_extrude_insets_and_warns)
{
    // The shared extrusion as the node and intents use it: pushed in, inset first; Inset=0 warns.
    Session39j2 s;
    const dn::ObjectId id = s.box(2, 2, 2, "0,0,0", "4,4,0", "4");
    dn::SubDNet net = dn::subdNet(*s.subd(id));
    std::vector<int> top;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (net.normal(int(f)).z > 0.9) top.push_back(int(f));
    dn::SubDNet a = net, b = net;
    dn::FaceExtrudeReport rep;
    std::string why;
    CHECK(dn::extrudeFacesInset(a, top, -2, ON_3dVector::UnsetVector, dn::FaceExtrude(), rep, why));
    CHECK(a.faces.size() == 24 + 8 + 8 && rep.warnings.empty() && std::abs(rep.insetUsed - 0.4) < 1e-9);
    CHECK(rep.text() == "1 region (faces joined edge to edge go together); inset 0.4 first (a ring of faces round each region); pushed in 2: a recess with a rim 0.4 wide.");
    dn::FaceExtrude none;
    none.inset = 0;
    CHECK(dn::extrudeFacesInset(b, top, -2, ON_3dVector::UnsetVector, none, rep, why));
    CHECK(rep.warnings.size() == 1 && rep.warnings[0].find("zero thickness") != std::string::npos);
}

TEST(subd39j2_insert_edge_at_a_height)
{
    Session39j2 s;
    const dn::ObjectId id = s.box(1, 1, 1, "-10,-10,0", "10,10,0", "100");
    // The four upright edges picked; cut at 30 (not the middle).
    const ON_SubD* sd = s.subd(id);
    const dn::SubDNet net = dn::subdNet(*sd);
    const dn::SubDIndex x = dn::subdIndex(*sd);
    int picked = 0;
    for (const auto& [eid, ab] : x.edges)
        if (std::abs(net.pts[size_t(ab.first)].z - net.pts[size_t(ab.second)].z) > 50) s.doc.selectSubDPart({id, dn::SubDPartEdge, eid}), ++picked;
    CHECK(picked == 4);
    s.said.clear();
    s.run.holdOptions({{"Height", "30"}});  // as run_command gives "InsertEdge Height=30"
    s.type({"InsertEdge"});
    CHECK(s.saidHas("Edge inserted at height 30"));
    const dn::SubDNet after = dn::subdNet(*s.subd(id));
    int at30 = 0;
    for (const auto& p : after.pts) at30 += std::abs(p.z - 30) < 1e-9;
    CHECK(at30 == 4 && after.faces.size() == 6 + 4);
}
