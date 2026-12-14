// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD extrude modes and SubDCap (docs/commands/subd_extrude_cap.md), SubDSplit and SubDLoopCut
// (docs/commands/subd_cut_loopcut.md), section 5 of each.
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDSymmetry.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setViewLookup([](const std::string&) { return std::optional<dn::Make2DView>(dn::Make2DView::standard("Front")); });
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
        doc.clearSelection();
        return doc.objects().back().id;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    void pickFaces(dn::ObjectId id, const std::function<bool(const ON_3dPoint&, const ON_3dVector&)>& take)
    {
        const ON_SubD* s = subd(id);
        const dn::SubDNet net = dn::subdNet(*s);
        const dn::SubDIndex x = dn::subdIndex(*s);
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (take(net.center(int(f)), net.normal(int(f)))) doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[f]});
    }
    int pickEdges(dn::ObjectId id, const std::function<bool(const ON_3dPoint&, const ON_3dPoint&)>& take, int most = 1000)
    {
        const ON_SubD* s = subd(id);
        const auto pts = dn::subdControlPoints(*s);
        int n = 0;
        for (const auto& [eid, ab] : dn::subdIndex(*s).edges)
            if (n < most && take(pts[size_t(ab.first)], pts[size_t(ab.second)]))
                doc.selectSubDPart({id, dn::SubDPartEdge, eid}), ++n;
        return n;
    }
    void pickPoints(dn::ObjectId id, const std::function<bool(const ON_3dPoint&)>& take)
    {
        const ON_SubD* s = subd(id);
        const auto pts = dn::subdControlPoints(*s);
        const dn::SubDIndex x = dn::subdIndex(*s);
        for (size_t i = 0; i < pts.size(); ++i)
            if (take(pts[i])) doc.selectSubDPart({id, dn::SubDPartVertex, x.vertexIds[i]});
    }
    size_t pickedFaces() const
    {
        size_t n = 0;
        for (const auto& p : doc.subdParts()) n += p.kind == dn::SubDPartFace;
        return n;
    }
};

// A tube of 12 x 2 faces round the z axis, radius 5, height 4, open at both ends.
std::unique_ptr<ON_SubD> tube()
{
    dn::SubDNet net;
    for (int k = 0; k <= 2; ++k)
        for (int i = 0; i < 12; ++i) net.pts.push_back(P(5 * std::cos(ON_PI * i / 6), 5 * std::sin(ON_PI * i / 6), 2.0 * k));
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 12; ++i) {
            const int a = k * 12 + i, b = k * 12 + (i + 1) % 12;
            net.faces.push_back({a, b, b + 12, a + 12});
        }
    return dn::subdOfNet(net);
}

bool top(const ON_3dPoint&, const ON_3dVector& n) { return n.z > 0.9; }

}  // namespace

TEST(subd_extrude_cap_1_region)
{
    // Two faces next to each other on top of a box 2 x 2 x 2: one block, no wall between them; Enter takes the
    // suggested distance (0.45 of the side length 2).
    Session s;
    const dn::ObjectId id = s.box(2);
    s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.x < 2; });
    s.type({"ExtrudeSubD", "Mode=Region"});
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 24 + 6);
    double high = 0;
    for (const auto& p : dn::subdControlPoints(*sd)) high = std::max(high, p.z);
    CHECK(near(high, 4.9));
    CHECK(s.pickedFaces() == 2);  // the new tops, to drag on with the gumball
    // 5: one undo step.
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 24);
}

TEST(subd_extrude_cap_2_individual)
{
    Session s;
    const dn::ObjectId id = s.box(2);
    s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.x < 2; });
    s.type({"ExtrudeSubD", "Mode=Individual", "1"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 24 + 8);
    // Remembered: the next ExtrudeSubD extrudes them one by one too.
    s.doc.undo();
    s.doc.clearPointSelection();
    s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.x < 2; });
    s.type({"ExtrudeSubD", "1"});
    CHECK(s.subd(id)->FaceCount() == 24 + 8);
    s.doc.undo();
    s.doc.clearPointSelection();
    s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.x < 2; });
    s.type({"ExtrudeSubD", "Mode=Region", "1"});
    CHECK(s.subd(id)->FaceCount() == 24 + 6);
}

TEST(subd_extrude_cap_3_edge_strip)
{
    // A flat strip of three faces; its three edges along y = 0 go out as one strip with shared joints, up along the
    // faces' normal.
    dn::SubDNet net;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 4; ++i) net.pts.push_back(P(i, j));
    for (int i = 0; i < 3; ++i) net.faces.push_back({i, i + 1, i + 5, i + 4});
    Session s;
    const dn::ObjectId id = s.doc.add(*dn::subdOfNet(net));
    CHECK(s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.y, 0) && near(b.y, 0); }) == 3);
    s.type({"ExtrudeSubD", "2"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->FaceCount() == 6 && sd->VertexCount() == 12);
    int raised = 0;
    for (const auto& p : dn::subdControlPoints(*sd)) raised += near(p.z, 2) && near(p.y, 0);
    CHECK(raised == 4);
    CHECK(s.pickedFaces() == 3);
    // The strip runs like its faces: every inner edge used once each way.
    dn::SubDNet check = dn::subdNet(*sd);
    CHECK(dn::orientFaces(check) == 0);
}

TEST(subd_extrude_cap_4_cap)
{
    // A tube open at both ends: one edge picked at the top caps the whole opening with one 12-sided face facing out.
    Session s;
    const dn::ObjectId id = s.doc.add(*tube());
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.z, 4) && near(b.z, 4); }, 1);
    s.type({"SubDCap"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->FaceCount() == 25);
    dn::SubDNet net = dn::subdNet(*sd);
    CHECK(net.faces.back().size() == 12 && net.normal(int(net.faces.size()) - 1).z > 0.99);
    CHECK(s.pickedFaces() == 1);
    // The whole bottom loop picked: capped too, closed.
    s.doc.clearPointSelection();
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.z, 0) && near(b.z, 0); });
    s.type({"SubDCap"});
    sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 26);
    net = dn::subdNet(*sd);
    CHECK(net.normal(int(net.faces.size()) - 1).z < -0.99);
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 25);
    // Not open: nothing to cap.
    s.doc.clearPointSelection();
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.z, 2) && near(b.z, 2); }, 1);
    s.type({"SubDCap"});
    CHECK(s.subd(id)->FaceCount() == 25 && s.said.find("open edges") != std::string::npos);
}

TEST(subd_extrude_cap_symmetric)
{
    // With Reflect on (the plane x = 2), the top face at x 0..2 brings its mirror copy at x 2..4: with Region they go
    // out as one block across the plane (6 sides), with Individual as two (8).
    Session s;
    const dn::ObjectId id = s.box(2);
    s.doc.setSelection({id});
    s.type({"Reflect", "2,0,0", "2,1,0"});
    s.doc.clearSelection();
    auto corner = [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.x < 1.5 && c.y < 1.5; };
    s.pickFaces(id, corner);
    s.type({"ExtrudeSubD", "Mode=Region", "1"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 24 + 6 && dn::subdSymmetry(*sd).IsSet());
    CHECK(s.pickedFaces() == 2);
    s.doc.undo();
    s.doc.clearPointSelection();
    s.pickFaces(id, corner);
    s.type({"ExtrudeSubD", "Mode=Individual", "1"});
    sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 24 + 8 && dn::subdSymmetry(*sd).IsSet());
}

TEST(subd_cut_1_split_face)
{
    // A box's top face split: two faces, the faces beside it get the middle points (five points each), still closed.
    Session s;
    const dn::ObjectId id = s.box(1);
    s.pickFaces(id, top);
    s.run.start("SubDSplit", "Direction=Auto");
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 7 && sd->VertexCount() == 10);
    CHECK(s.pickedFaces() == 2);
    // 2: both halves split again: across the first cut, its middle point used by both (13 points, not 14).
    s.type({"SubDSplit"});
    sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 9 && sd->VertexCount() == 13);
    std::set<std::pair<long, long>> seen;
    bool repeated = false;
    for (const auto& p : dn::subdControlPoints(*sd))
        repeated = repeated || !seen.insert({std::lround(p.x * 1000) * 100000 + std::lround(p.y * 1000), std::lround(p.z * 1000)}).second;
    CHECK(!repeated);
    // One undo step each.
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 7);
}

TEST(subd_cut_3_loop_cut)
{
    // A side face of a box: a loop of edges right round the box.
    Session s;
    const dn::ObjectId id = s.box(1);
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return n.y < -0.9; });
    s.run.start("SubDLoopCut", "Direction=Vertical");
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 10 && sd->VertexCount() == 12);
    CHECK(s.pickedFaces() == 8);
    // In the Front view, Vertical cuts upright on the screen: the new points at x = 2 (front, top, back, bottom).
    const auto pts = dn::subdControlPoints(*sd);
    for (size_t i = 8; i < pts.size(); ++i) CHECK(near(pts[i].x, 2));
}

TEST(subd_cut_loop_stops)
{
    // A row of three quads ending in a triangle: the ring stops at the triangle, which gets the middle point (four
    // points, still joined), and at the open edges.
    dn::SubDNet net;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 4; ++i) net.pts.push_back(P(i, j));
    net.pts.push_back(P(4, 0.5));
    for (int i = 0; i < 3; ++i) net.faces.push_back({i, i + 1, i + 5, i + 4});
    net.faces.push_back({3, 8, 7});
    // From the first quad, the cut across its sides x = 0 and x = 1 ... Horizontal in the Top view: lying flat.
    const dn::CutView topView;  // right x, up y
    const auto cut = dn::loopCut(net, {0}, dn::CutDirection::Horizontal, topView);
    CHECK(cut.size() == 6 && net.faces.size() == 7);
    CHECK(net.faces[3].size() == 4);  // the triangle with the middle point of its side x = 3
    CHECK(dn::subdOfNet(net) != nullptr);
    // SubDSplit leaves triangles alone.
    dn::SubDNet tri;
    tri.pts = {P(0, 0), P(1, 0), P(0, 1)};
    tri.faces = {{0, 1, 2}};
    CHECK(dn::splitFaceMiddle(tri, 0, dn::CutDirection::Auto, topView) < 0);
    // A five-sided face: from its first point to the opposite one.
    dn::SubDNet five;
    for (int i = 0; i < 5; ++i) five.pts.push_back(P(std::cos(2 * ON_PI * i / 5), std::sin(2 * ON_PI * i / 5)));
    five.faces = {{0, 1, 2, 3, 4}};
    CHECK(dn::splitFaceMiddle(five, 0, dn::CutDirection::Auto, topView) == 1);
    CHECK(five.faces[0] == std::vector<int>({0, 1, 2}) && five.faces[1] == std::vector<int>({2, 3, 4, 0}));
}

TEST(subd_cut_4_two_points_and_edges)
{
    Session s;
    const dn::ObjectId id = s.box(1);
    // Two opposite corners of the top face: an edge between them.
    s.pickPoints(id, [](const ON_3dPoint& p) { return near(p.z, 4) && near(p.x, p.y); });
    s.type({"SubDSplit"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 7 && sd->VertexCount() == 8);
    // An edge: a point at its middle, picked.
    s.doc.clearPointSelection();
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.z, 0) && near(b.z, 0); }, 1);
    s.type({"SubDSplit"});
    sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->VertexCount() == 9);
    CHECK(s.doc.subdParts().size() == 1 && s.doc.subdParts()[0].kind == dn::SubDPartVertex);
}

TEST(subd_cut_5_direction_on_screen)
{
    // The front face in the Front view: Vertical cuts upright (new points at x = 2), Horizontal flat (z = 2).
    for (const char* dir : {"Direction=Vertical", "Direction=Horizontal"}) {
        Session s;
        const dn::ObjectId id = s.box(1);
        s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return n.y < -0.9; });
        s.run.start("SubDSplit", dir);  // the option with the command: the faces are picked, so it runs at once
        const auto pts = dn::subdControlPoints(*s.subd(id));
        CHECK(pts.size() == 10);
        const bool vertical = std::string(dir).find("Vertical") != std::string::npos;
        for (size_t i = 8; i < pts.size(); ++i) CHECK(vertical ? near(pts[i].x, 2) : near(pts[i].z, 2));
    }
}

TEST(subd_cut_symmetric)
{
    // With Reflect on, splitting a face on one side splits its mirror copy alike.
    Session s;
    const dn::ObjectId id = s.box(2);
    s.doc.setSelection({id});
    s.type({"Reflect", "2,0,0", "2,1,0"});
    s.doc.clearSelection();
    s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.x < 1.5 && c.y < 1.5; });
    s.run.start("SubDSplit", "Direction=Auto");
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 26 && dn::subdSymmetry(*sd).IsSet());
    CHECK(s.pickedFaces() == 4);
}

TEST(subd_extrude_cap_inner_edge)
{
    // An edge between two faces (on a box) goes out too: a fin along the mean of the two faces' normals.
    Session s;
    const dn::ObjectId id = s.box(1);
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.z, 4) && near(b.z, 4) && near(a.y, 0) && near(b.y, 0); }, 1);
    s.type({"ExtrudeSubD", "1"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->FaceCount() == 7);
}
