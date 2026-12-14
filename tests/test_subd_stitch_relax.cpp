// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Stitch with faces taken off, two-point Stitch and SubDRelax (docs/commands/subd_stitch_relax.md, section 5).
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDRelax.h"
#include "core/SubDView.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) < tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = dn::SubDFaceCounts{};
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId box(const char* a, const char* b, int n = 1)
    {
        dn::SubDFaceCounts c;
        c.x = c.y = c.z = n;
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = c;
        type({"SubDBox", a, b, "4"});
        return doc.objects().back().id;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    void pickEdges(dn::ObjectId id, const std::function<bool(const ON_3dPoint&, const ON_3dPoint&)>& take)
    {
        const ON_SubD* s = subd(id);
        const auto pts = dn::subdControlPoints(*s);
        for (const auto& [eid, ab] : dn::subdIndex(*s).edges)
            if (take(pts[size_t(ab.first)], pts[size_t(ab.second)])) doc.selectSubDPart({id, dn::SubDPartEdge, eid});
    }
    void pickPoint(dn::ObjectId id, const ON_3dPoint& p)
    {
        const ON_SubD* s = subd(id);
        const auto pts = dn::subdControlPoints(*s);
        const auto x = dn::subdIndex(*s);
        for (size_t i = 0; i < pts.size(); ++i)
            if (pts[i].DistanceTo(p) < 1e-9) doc.selectSubDPart({id, dn::SubDPartVertex, x.vertexIds[i]});
    }
};

// A flat grid of n x n faces on z = 0, side 1, its middle points given a push.
dn::SubDNet grid(int n)
{
    dn::SubDNet g;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) g.pts.push_back(P(i, j));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            g.faces.push_back({a, a + 1, a + n + 2, a + n + 1});
        }
    return g;
}

}  // namespace

TEST(subd_stitch_relax_1_closed_boxes)
{
    // Two closed boxes side by side; the facing sides' four edges each (edges with two faces): those sides are taken
    // off and the boxes stitched into one closed SubD.
    Session s;
    const dn::ObjectId a = s.box("0,0,0", "4,4,0"), b = s.box("5,0,0", "9,4,0");
    s.pickEdges(a, [](const ON_3dPoint& p, const ON_3dPoint& q) { return near(p.x, 4) && near(q.x, 4); });
    s.pickEdges(b, [](const ON_3dPoint& p, const ON_3dPoint& q) { return near(p.x, 5) && near(q.x, 5); });
    s.type({"Stitch"});
    const ON_SubD* r = s.subd(a);
    if (!r || s.doc.find(b)) std::printf("  stitch said: %s\n", s.said.c_str());
    CHECK(!s.doc.find(b) && r);
    CHECK(r && r->FaceCount() == 10 && r->VertexCount() == 12 && r->IsSolid() && r->IsValid());
    CHECK(s.said.find("2 faces facing") != std::string::npos);
    // The seam lies between the two (welded to the middle, relaxed along it).
    if (r) {
        const auto pts = dn::subdControlPoints(*r);
        int mid = 0;
        for (const auto& p : pts)
            if (p.x > 4.2 && p.x < 4.8) ++mid;
        CHECK(mid == 4);
    }
    // One undo step back to the two boxes.
    CHECK(s.doc.undo());
    CHECK(s.doc.find(b) && s.subd(a)->FaceCount() == 6 && s.subd(b)->FaceCount() == 6);
}

TEST(subd_stitch_relax_2_two_points)
{
    Session s;
    const dn::ObjectId a = s.box("0,0,0", "4,4,0"), b = s.box("5,0,0", "9,4,0");
    s.pickPoint(a, P(4, 0, 0));
    s.pickPoint(b, P(5, 0, 0));
    s.type({"Stitch"});
    const ON_SubD* r = s.subd(a);
    CHECK(!s.doc.find(b) && r && r->VertexCount() == 15 && r->FaceCount() == 12);
    CHECK(s.said.find("welded into one") != std::string::npos);
}

TEST(subd_stitch_relax_3_core)
{
    // Runs and alignment: a closed run matched to one turned the other way and started elsewhere.
    dn::SubDNet n;
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 4; ++i) n.pts.push_back(P(std::cos(i * ON_PI / 2), std::sin(i * ON_PI / 2), k));
    const auto runs = dn::edgeRuns(n, {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {5, 4}, {6, 5}, {7, 6}, {4, 7}});
    CHECK(runs.size() == 2 && runs[0].closed && runs[1].closed && runs[0].pts.size() == 4);
    if (runs.size() == 2) {
        const auto b = dn::alignRuns(n, runs[0], runs[1]);
        CHECK(b.size() == 4);
        for (size_t i = 0; i < b.size() && b.size() == 4; ++i) CHECK(b[i] == runs[0].pts[i] + 4);
    }
    // Branching edges are refused.
    std::string why;
    CHECK(dn::edgeRuns(n, {{0, 1}, {0, 2}, {0, 3}}, &why).empty() && !why.empty());
    // Ring distances on a grid.
    const dn::SubDNet g = grid(4);
    const auto d = dn::ringDistances(g, {12}, 2);
    CHECK(d.at(12) == 0 && d.at(7) == 1 && d.at(2) == 2 && !d.count(0));
}

TEST(subd_stitch_relax_4_relax_local_tangential)
{
    // A box of 2 x 2 x 2 faces; the top's middle point pushed sideways. Relaxing it pulls it back toward the middle
    // while it stays on the top (Tangential), and the box keeps its size.
    Session s;
    const dn::ObjectId id = s.box("0,0,0", "4,4,0", 2);
    dn::SubDNet net = dn::subdNet(*s.subd(id));
    int top = -1;
    for (size_t i = 0; i < net.pts.size(); ++i)
        if (net.pts[i].DistanceTo(P(2, 2, 4)) < 1e-9) top = int(i);
    CHECK(top >= 0);
    if (top < 0) return;
    net.pts[size_t(top)] = P(3.2, 2.6, 4);
    std::string why;
    CHECK(dn::replaceWithNet(s.doc, id, net, why));
    s.pickPoint(id, P(3.2, 2.6, 4));
    ON_BoundingBox before = dn::subdSurfaceMesh(*s.subd(id)).BoundingBox();
    s.type({"SubDRelax", "Iterations=8"});
    s.run.input(dn::Input::enter());
    const auto pts = dn::subdControlPoints(*s.subd(id));
    const ON_3dPoint p = pts[size_t(top)];
    CHECK(near(p.z, 4, 0.02));  // slides along the top (it bends a little as the ring round it moves)
    CHECK(p.DistanceTo(P(2, 2, 4)) < P(3.2, 2.6, 4).DistanceTo(P(2, 2, 4)) * 0.6);
    const ON_BoundingBox after = dn::subdSurfaceMesh(*s.subd(id)).BoundingBox();
    CHECK(near(after.Diagonal().Length(), before.Diagonal().Length(), 0.05 * before.Diagonal().Length()));
    // One undo step.
    CHECK(s.doc.undo());
    CHECK(dn::subdControlPoints(*s.subd(id))[size_t(top)].DistanceTo(P(3.2, 2.6, 4)) < 1e-9);
}

TEST(subd_stitch_relax_5_whole_keeps_boundary)
{
    // An open grid with its inner points jumbled: SubDRelax Whole moves the inner points, the outline stays.
    Session s;
    dn::SubDNet g = grid(4);
    for (size_t i = 0; i < g.pts.size(); ++i) {
        const int x = int(i % 5), y = int(i / 5);
        if (x > 0 && x < 4 && y > 0 && y < 4) g.pts[i] = g.pts[i] + ON_3dVector(0.3 * std::sin(i * 1.7), 0.3 * std::cos(i * 2.3), 0.4 * std::sin(double(i)));
    }
    const dn::ObjectId id = s.doc.add(*dn::subdOfNet(g));
    const auto before = dn::subdControlPoints(*s.subd(id));
    s.type({"SubDRelax", "Whole"});
    s.run.input(dn::Input::enter());
    const auto after = dn::subdControlPoints(*s.subd(id));
    CHECK(after.size() == before.size());
    int innerMoved = 0, edgeMoved = 0;
    for (size_t i = 0; i < before.size() && after.size() == before.size(); ++i) {
        const int x = int(i % 5), y = int(i / 5);
        const bool inner = x > 0 && x < 4 && y > 0 && y < 4;
        if (before[i].DistanceTo(after[i]) > 1e-9) ++(inner ? innerMoved : edgeMoved);
    }
    CHECK(innerMoved == 9 && edgeMoved == 0);
    // Without PreserveBoundary the outline moves too.
    s.type({"SubDRelax", "Whole", "PreserveBoundary=No"});
    s.run.input(dn::Input::enter());
    const auto third = dn::subdControlPoints(*s.subd(id));
    CHECK(third[1].DistanceTo(after[1]) > 1e-9 || third[5].DistanceTo(after[5]) > 1e-9);
    s.type({"SubDRelax", "Whole", "PreserveBoundary=Yes"});  // back to the default for the tests after
    s.run.input(dn::Input::enter());
    // Written where the SubD panel reads it, and read back from there (the panel's value wins).
    CHECK(dn::rememberedOption("SubDRelax", "PreserveBoundary") == "Yes" && dn::rememberedOption("SubDRelax", "Strength") == "25");
    dn::rememberOption("SubDRelax", "Rings", "3");
    s.type({"SubDRelax", "Whole"});
    CHECK(s.run.promptLine().find("Rings=3") != std::string::npos);
    s.run.input(dn::Input::escape());
    dn::rememberOption("SubDRelax", "Rings", "1");
}
