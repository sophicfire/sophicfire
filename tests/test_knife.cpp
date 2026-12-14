// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Knife and KnifeProject (docs/commands/knife.md, section 5): clicked paths on a SubD box and a mesh box, the midpoint
// snap, the angle constraint, Through, a closed loop, symmetric editing, a projected circle and the typed form.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Knife.h"
#include "core/SubD.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "core/commands/MeshPrimitiveCommands.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

// A parallel view looking along `f` (unit), up as near +Z as it goes.
dn::Make2DView viewAlong(ON_3dVector f)
{
    f.Unitize();
    dn::Make2DView v;
    v.name = "Test";
    v.perspective = false;
    v.forward = f;
    ON_3dVector up = ON_3dVector::ZAxis - (ON_3dVector::ZAxis * f) * f;
    if (!up.Unitize()) up = ON_3dVector::YAxis;
    v.up = up;
    v.right = ON_CrossProduct(up, -f);
    v.right.Unitize();
    v.eye = ON_3dPoint(0, 0, 0) - 50 * f;
    return v;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    dn::Make2DView view = dn::Make2DView::standard("Top");
    unsigned held = 0;
    // The boxes' face counts are remembered for the whole run: put back as they were (later tests rely on them).
    dn::MeshFaceCounts meshCounts = dn::MeshPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box);
    dn::SubDFaceCounts subdCounts = dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box);
    ~Session()
    {
        dn::MeshPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = meshCounts;
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = subdCounts;
        dn::knifeResetOptions();
    }
    Session()
    {
        dn::knifeResetOptions();  // remembered for the whole run: each test starts from the defaults
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setViewLookup([this](const std::string&) { return std::optional<dn::Make2DView>(view); });
        run.setHeldKeys([this] { return held; });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        if (std::getenv("DN_DEBUG_KNIFE"))
            for (const auto& m : said) std::printf("    said: %s\n", m.c_str());
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    // A click at a model point: the sight line of the view through it, 0.01 model units a pixel.
    void click(const ON_3dPoint& p)
    {
        showNets();
        const ON_3dVector f = view.forward;
        run.setCursorRay(ON_Line(p - 40 * f, p + 40 * f), [](const ON_3dPoint&) { return 0.01; });
        run.input(dn::Input::picked(p));
    }
    void enter()
    {
        run.setCursorRay(std::nullopt, {});
        run.input(dn::Input::enter());
        if (std::getenv("DN_DEBUG_KNIFE"))
            for (const auto& m : said) std::printf("    said: %s\n", m.c_str());
    }
    // These tests click on the control net: the SubD shown as its net (tests/test_fixes_77p.cpp clicks on smooth ones).
    void showNets()
    {
        for (const dn::Object& o : doc.objects())
            if (ON_SubD::Cast(o.geometry.get())) doc.setPointsOn(o.id, true);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_SubD* subd(dn::ObjectId id) const { return ON_SubD::Cast(doc.find(id)->geometry.get()); }
    const ON_Mesh* mesh(dn::ObjectId id) const { return ON_Mesh::Cast(doc.find(id)->geometry.get()); }
    dn::SubDNet net(dn::ObjectId id) const { return dn::subdNet(*subd(id)); }
    bool saidSomething(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
};

int mostFacesOnAnEdge(const dn::SubDNet& net)
{
    int most = 0;
    for (const auto& [e, n] : net.edges()) most = std::max(most, n);
    return most;
}
bool hasPoint(const dn::SubDNet& net, const ON_3dPoint& p, double tol = 1e-9)
{
    return std::any_of(net.pts.begin(), net.pts.end(), [&](const ON_3dPoint& q) { return q.DistanceTo(p) <= tol; });
}
// A mesh's polygons: its faces, each n-gon's triangles counted once.
int polygons(const ON_Mesh& m)
{
    int n = m.m_F.Count();
    for (unsigned i = 0; i < m.NgonUnsignedCount(); ++i)
        if (const ON_MeshNgon* g = m.Ngon(i)) n -= int(g->m_Fcount) - 1;
    return n;
}
int mostFacesOnAMeshEdge(const ON_Mesh& m)
{
    const ON_MeshTopology& t = m.Topology();
    int most = 0;
    for (int e = 0; e < t.m_tope.Count(); ++e) most = std::max(most, t.m_tope[e].m_topf_count);
    return most;
}
// A slanting view that sees the top (+Z) and the front (-Y) of a box.
dn::Make2DView topAndFront() { return viewAlong(ON_3dVector(0.4, 1, -1)); }

}  // namespace

TEST(knife_1_subd_box_three_clicks)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId id = s.last();
    s.doc.clearSelection();
    const size_t undoBefore = s.doc.undoCount();
    s.view = topAndFront();
    s.run.typed("Knife");
    CHECK(s.run.active() && s.run.prompt().wantsRay && s.run.prompt().backspaceTyped == "Undo");
    s.click(P(0, 2, 4));  // an edge (its middle)
    s.click(P(4, 0, 4));  // a vertex
    // The preview shows the cut so far and the point it would make.
    {
        const ON_3dVector f = s.view.forward;
        s.run.setCursorRay(ON_Line(P(2, 0, 0) - 40 * f, P(2, 0, 0) + 40 * f), [](const ON_3dPoint&) { return 0.01; });
        const dn::Preview pv = s.run.preview(P(2, 0, 0));
        bool red = false;
        for (const auto& m : pv.marks) red = red || (m.color == ON_Color(232, 71, 43) && m.curves.size() == 2);
        CHECK(red && pv.markers.size() == 2);
    }
    s.click(P(2, 0, 0));  // on across the front face to the bottom edge
    s.enter();
    CHECK(!s.run.active());
    const dn::SubDNet net = s.net(id);
    CHECK(net.faces.size() == 8 && net.pts.size() == 10);
    CHECK(mostFacesOnAnEdge(net) == 2);
    CHECK(s.subd(id)->IsSolid());
    CHECK(hasPoint(net, P(0, 2, 4)) && hasPoint(net, P(2, 0, 0)));
    // One undo step: undone, the box is as it was.
    CHECK(s.doc.undoCount() == undoBefore + 1);
    CHECK(s.doc.undo());
    CHECK(s.net(id).faces.size() == 6 && s.net(id).pts.size() == 8);
}

TEST(knife_2_mesh_box_three_clicks)
{
    Session s;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId id = s.last();
    s.doc.clearSelection();
    s.view = topAndFront();
    s.run.typed("Knife");
    s.click(P(0, 2, 4));
    s.click(P(4, 0, 4));
    s.click(P(2, 0, 0));
    s.enter();
    const ON_Mesh* m = s.mesh(id);
    CHECK(m && m->IsValid() && m->IsClosed());
    CHECK(m->Topology().TopVertexCount() == 10);
    CHECK(polygons(*m) == 8);
    CHECK(mostFacesOnAMeshEdge(*m) == 2);
    CHECK(s.doc.undo());
    CHECK(polygons(*s.mesh(id)) == 6);
}

TEST(knife_3_midpoint_snap)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId id = s.last();
    s.doc.clearSelection();
    s.run.typed("Knife");
    s.click(P(1.9, 0.01, 4));   // near the front edge's middle (0.1 away: within the snap)
    s.click(P(2.08, 3.99, 4));  // near the back edge's middle
    s.enter();
    dn::SubDNet net = s.net(id);
    CHECK(hasPoint(net, P(2, 0, 4), 1e-9) && hasPoint(net, P(2, 4, 4), 1e-9));
    CHECK(net.faces.size() == 7 && net.pts.size() == 10);
    // Midpoint=No: the point lands where clicked.
    s.run.typed("Knife");
    s.run.typed("Midpoint=No");
    s.click(P(0.01, 1.0, 4));
    s.click(P(1.0, 0.01, 4));
    s.enter();
    net = s.net(id);
    CHECK(hasPoint(net, P(0, 1, 4), 1e-9) && hasPoint(net, P(1, 0, 4), 1e-9));
    // Midpoint=Yes again: near a point already there the snap takes it (no new point there); the front side's piece
    // from 2 to 4 snaps to its own middle.
    const size_t before = net.pts.size();
    s.run.typed("Knife");
    s.run.typed("Midpoint=Yes");
    s.click(P(2.9, 0.01, 4));
    s.click(P(2.05, 3.99, 4));  // the point the first cut made
    s.enter();
    net = s.net(id);
    CHECK(net.pts.size() == before + 1 && hasPoint(net, P(3, 0, 4), 1e-9));
}

TEST(knife_4_angle_constraint)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId id = s.last();
    s.doc.clearSelection();
    s.run.typed("Knife");
    s.click(P(0.001, 1, 4));  // the left edge at y 1
    s.held = dn::CommandContext::HeldControl | dn::CommandContext::HeldOption;  // Option: a point inside the face
    s.click(P(2, 1.6, 4));  // 16.7 degrees from the first point on screen: held to 15
    s.held = 0;
    s.click(P(3.999, 3, 4));  // the right edge
    s.enter();
    const dn::SubDNet net = s.net(id);
    CHECK(net.faces.size() == 7);
    int inside = 0;
    for (const auto& p : net.pts)
        if (std::abs(p.z - 4) < 1e-9 && p.x > 0.1 && p.x < 3.9 && p.y > 0.1 && p.y < 3.9) {
            ++inside;
            const double deg = std::atan2(p.y - 1, p.x - 0) * 180 / ON_PI;
            CHECK(std::abs(deg - 15) < 1e-6);
        }
    CHECK(inside == 1);
    // Angle=30 as an option: always on, in 30 degree steps.
    Session t;
    CHECK(t.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    t.doc.clearSelection();
    t.run.typed("Knife");
    t.run.typed("Angle=30");
    t.run.typed("InFace=Yes");
    t.click(P(0.001, 1, 4));
    t.click(P(2, 2.4, 4));  // 35 degrees: held to 30
    t.run.typed("Angle=0");
    t.run.typed("InFace=No");
    t.click(P(3.999, 3.6, 4));
    t.enter();
    int found = 0;
    for (const auto& p : t.net(t.last()).pts)
        if (std::abs(p.z - 4) < 1e-9 && p.x > 0.1 && p.x < 3.9 && p.y > 0.1 && p.y < 3.9)
            found += std::abs(std::atan2(p.y - 1, p.x) * 180 / ON_PI - 30) < 1e-6;
    CHECK(found == 1);
}

TEST(knife_5_through)
{
    for (const bool through : {false, true}) {
        Session s;
        CHECK(s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
        const dn::ObjectId id = s.last();
        s.doc.clearSelection();
        s.run.typed("Knife");
        if (through) s.run.typed("Through=Yes");
        s.click(P(0.01, 2, 4));
        s.click(P(3.99, 2, 4));
        s.enter();
        const dn::SubDNet net = s.net(id);
        CHECK(s.subd(id)->IsSolid() && mostFacesOnAnEdge(net) == 2);
        if (!through) {
            CHECK(net.faces.size() == 7 && net.pts.size() == 10);
            CHECK(!hasPoint(net, P(2, 2, 0)) && !hasPoint(net, P(0, 2, 0)));
        } else {
            // The far side too: the bottom cut, and the two sides seen edge on joined into a ring round the box.
            CHECK(net.faces.size() == 10 && net.pts.size() == 12);
            CHECK(hasPoint(net, P(0, 2, 0)) && hasPoint(net, P(4, 2, 0)));
        }
    }
}

TEST(knife_6_closed_loop)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=3 YFaces=3 ZFaces=3 0,0,0 6,6,0 6"));
    const dn::ObjectId id = s.last();
    s.doc.clearSelection();
    s.run.typed("Knife");
    s.run.typed("InFace=Yes");  // inside the faces (card 77P: otherwise only on edges and vertices)
    for (const ON_3dPoint& p : {P(1, 1, 6), P(5, 1, 6), P(5, 5, 6), P(1, 5, 6)}) s.click(p);
    CHECK(s.run.prompt().options.size() >= 4);  // Close offered
    s.click(P(1.02, 0.99, 6));  // the first point again: the loop closes
    CHECK(s.run.active() && s.run.prompt().text.find("closed") != std::string::npos);
    s.enter();
    const dn::SubDNet net = s.net(id);
    CHECK(s.subd(id)->IsSolid() && mostFacesOnAnEdge(net) == 2);
    int inner = 0, outer = 0, across = 0;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        if (net.normal(int(f)).z < 0.9) continue;
        bool in = true, out = true;
        for (int v : net.faces[f]) {
            const ON_3dPoint& p = net.pts[size_t(v)];
            const bool strictlyIn = p.x > 1 + 1e-9 && p.x < 5 - 1e-9 && p.y > 1 + 1e-9 && p.y < 5 - 1e-9;
            const bool strictlyOut = p.x < 1 - 1e-9 || p.x > 5 + 1e-9 || p.y < 1 - 1e-9 || p.y > 5 + 1e-9;
            if (strictlyOut) in = false;
            if (strictlyIn) out = false;
        }
        inner += in, outer += out, across += !in && !out;
    }
    CHECK(inner == 9 && outer == 8 && across == 0);
    // A loop inside one face: the face's own inner part and two around it.
    Session t;
    CHECK(t.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    t.doc.clearSelection();
    t.run.typed("Knife");
    t.run.typed("InFace=Yes");
    for (const ON_3dPoint& p : {P(1, 1, 4), P(3, 1, 4), P(3, 3, 4), P(1, 3, 4)}) t.click(p);
    t.run.typed("Close");
    t.enter();
    const dn::SubDNet n2 = t.net(t.last());
    CHECK(n2.faces.size() == 8 && n2.pts.size() == 12 && t.subd(t.last())->IsSolid() && mostFacesOnAnEdge(n2) == 2);
}

TEST(knife_7_symmetric_edit)
{
    dn::setMirrorEdit({dn::MirrorAxis::X, false});
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=1 ZFaces=1 -2,0,0 2,4,0 4"));
    const dn::ObjectId id = s.last();
    s.doc.clearSelection();
    s.doc.select(id);
    CHECK(s.line("Knife 1,0,4 1,4,4 Enter"));
    const dn::SubDNet net = s.net(id);
    CHECK(hasPoint(net, P(1, 0, 4)) && hasPoint(net, P(1, 4, 4)));
    CHECK(hasPoint(net, P(-1, 0, 4)) && hasPoint(net, P(-1, 4, 4)));  // the mirror side
    CHECK(net.pts.size() == 16 && net.faces.size() == 12 && s.subd(id)->IsSolid());
    CHECK(s.saidSomething("mirror side"));
    dn::setMirrorEdit({});
}

TEST(knife_8_project_circle_ring)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=3 YFaces=3 ZFaces=3 0,0,0 6,6,0 6"));
    const dn::ObjectId box = s.last();
    CHECK(s.line("Circle 3,3,10 2"));
    const dn::ObjectId circle = s.last();
    const size_t faces = s.net(box).faces.size(), pts = s.net(box).pts.size();
    s.doc.clearSelection();
    s.doc.select(circle);
    s.doc.select(box);
    CHECK(s.line("KnifeProject Direction=Z"));
    const dn::SubDNet net = s.net(box);
    CHECK(net.faces.size() == faces + 8 && net.pts.size() == pts + 8);
    int onRing = 0;
    for (size_t i = pts; i < net.pts.size(); ++i) {
        const ON_3dPoint& p = net.pts[i];
        onRing += std::abs(p.z - 6) < 1e-9 && std::abs(p.DistanceTo(P(3, 3, 6)) - 2) < 0.02;  // on the sampled circle (its chords sag under 1 %)
    }
    CHECK(onRing == 8);
    CHECK(s.subd(box)->IsSolid() && mostFacesOnAnEdge(net) == 2);
    // The ring's new edges make one closed loop: each new point joined to two other new points.
    int twoEach = 0;
    for (size_t i = pts; i < net.pts.size(); ++i) {
        int n = 0;
        for (const auto& [e, c] : net.edges())
            if ((e.first == int(i) && size_t(e.second) >= pts) || (e.second == int(i) && size_t(e.first) >= pts)) ++n;
        twoEach += n == 2;
    }
    CHECK(twoEach == 8);
}

TEST(knife_9_typed_points_and_parts)
{
    // As MCP's run_command types it: points in model coordinates, then Enter; on a mesh.
    Session s;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId id = s.last();
    s.doc.clearSelection();
    CHECK(s.line("Knife 0,2,4 4,0,4 2,0,0 Enter"));
    CHECK(polygons(*s.mesh(id)) == 8 && s.mesh(id)->IsClosed() && s.mesh(id)->Topology().TopVertexCount() == 10);
    CHECK(s.saidSomething("Knife: 2 new points"));
    // A SubD by its parts' names (60A: edge@id, vertex@id), Through as an option on the line.
    Session t;
    CHECK(t.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId sd = t.last();
    const ON_SubD* sub = t.subd(sd);
    const dn::SubDIndex x = dn::subdIndex(*sub);
    const dn::SubDNet net = t.net(sd);
    unsigned front = 0, back = 0;
    for (const auto& [eid, ab] : x.edges) {
        const ON_3dPoint a = net.pts[size_t(ab.first)], b = net.pts[size_t(ab.second)];
        if (a.z == 4 && b.z == 4 && a.y == 0 && b.y == 0) front = eid;
        if (a.z == 4 && b.z == 4 && a.y == 4 && b.y == 4) back = eid;
    }
    CHECK(front && back);
    t.doc.clearSelection();
    t.doc.select(sd);
    CHECK(t.line("Knife Through=Yes edge@" + std::to_string(front) + " edge@" + std::to_string(back) + "/0.5 Enter"));
    const dn::SubDNet after = t.net(sd);
    CHECK(hasPoint(after, P(2, 0, 4)) && hasPoint(after, P(2, 4, 4)));
    CHECK(hasPoint(after, P(2, 0, 0)) && hasPoint(after, P(2, 4, 0)));  // Through: the bottom too
    CHECK(t.subd(sd)->IsSolid() && mostFacesOnAnEdge(after) == 2);
    // A path that ends inside a face: the piece to it is left out and said.
    Session u;
    CHECK(u.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    u.doc.clearSelection();
    CHECK(!u.line("Knife 1,1,4 3,3,4 Enter") || u.net(u.last()).faces.size() == 6);
    // Undo (Backspace) takes the last point back.
    Session v;
    CHECK(v.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    v.doc.clearSelection();
    v.run.typed("Knife");
    for (const char* w : {"0,2,4", "2,4,4", "4,2,4", "Undo", "2,0,4"}) v.run.typed(w);
    v.run.input(dn::Input::enter());
    const dn::SubDNet nv = v.net(v.last());
    CHECK(hasPoint(nv, P(2, 0, 4)) && hasPoint(nv, P(2, 4, 4)) && !hasPoint(nv, P(4, 2, 4)));
}

// Card 75B (docs/commands/batch75_leftover_fixes.md, 一 4; L88): a mesh cut by Knife keeps its texture coordinates and
// vertex colours: each new point takes them from where it lies on the face it came from, the old points keep theirs; a
// UV seam (two vertices at one place with different UVs) stays a seam.
TEST(knife_10_mesh_keeps_uv_and_colours)
{
    Session s;
    // A flat 4 x 4 grid of quads, u = x / 4, red = 60 x; v = 1 - y / 4 on the left half, y / 4 on the right: the column
    // x = 2 is there twice, once for each half (a seam).
    auto uvAt = [](double x, double y, bool left) { return ON_2fPoint(float(x / 4), float(left ? 1 - y / 4 : y / 4)); };
    auto redAt = [](double x) { return int(std::lround(60 * x)); };
    ON_Mesh m;
    int left[5][5], right[5][5];
    auto vertex = [&](int i, int j, bool l) {
        const int v = m.VertexCount();
        m.SetVertex(v, P(i, j, 0));
        m.m_T.Append(uvAt(i, j, l));
        m.m_C.Append(ON_Color(redAt(i), 100, 50));
        return v;
    };
    for (int i = 0; i <= 4; ++i)
        for (int j = 0; j <= 4; ++j) {
            if (i <= 2) left[i][j] = vertex(i, j, true);
            if (i >= 2) right[i][j] = vertex(i, j, false);
        }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            auto& g = i < 2 ? left : right;
            m.SetQuad(m.m_F.Count(), g[i][j], g[i + 1][j], g[i + 1][j + 1], g[i][j + 1]);
        }
    m.ComputeVertexNormals();
    CHECK(m.IsValid() && m.m_T.Count() == m.VertexCount());
    const dn::ObjectId id = s.doc.add(m);
    s.doc.clearSelection();
    // Across the grid: through both halves and the seam.
    CHECK(s.line("Knife 0.5,0,0 3.5,4,0 Enter"));
    const ON_Mesh* cut = s.mesh(id);
    CHECK(cut && cut->IsValid() && cut->m_F.Count() > 16);
    if (!cut) return;
    CHECK(cut->m_T.Count() == cut->VertexCount());
    CHECK(cut->m_C.Count() == cut->VertexCount());
    if (cut->m_T.Count() != cut->VertexCount() || cut->m_C.Count() != cut->VertexCount()) return;
    // Every corner's UV and colour are those of its place, on its side of the seam.
    int bad = 0, onSeam = 0;
    for (int f = 0; f < cut->m_F.Count(); ++f) {
        const ON_MeshFace& F = cut->m_F[f];
        const int n = F.IsQuad() ? 4 : 3;
        double mx = 0;
        for (int k = 0; k < n; ++k) mx += cut->Vertex(F.vi[k]).x / n;
        const bool l = mx < 2;
        for (int k = 0; k < n; ++k) {
            const ON_3dPoint p = cut->Vertex(F.vi[k]);
            const ON_2fPoint want = uvAt(p.x, p.y, l), got = cut->m_T[F.vi[k]];
            if (std::abs(want.x - got.x) > 1e-4 || std::abs(want.y - got.y) > 1e-4) ++bad;
            if (std::abs(cut->m_C[F.vi[k]].Red() - redAt(p.x)) > 1 || cut->m_C[F.vi[k]].Green() != 100) ++bad;
            if (std::abs(p.x - 2) < 1e-9) ++onSeam;
        }
    }
    CHECK(bad == 0);
    if (bad) std::printf("    %d corners with the wrong UV or colour\n", bad);
    // The cut mesh for a picture (DN_75B_DUMP=<folder>): vertices "x y u v r g b", then faces "a b c d".
    if (const char* dump = std::getenv("DN_75B_DUMP"))
        if (FILE* f = std::fopen((std::string(dump) + "/knife_uv.txt").c_str(), "w")) {
            std::fprintf(f, "%d %d\n", cut->VertexCount(), cut->m_F.Count());
            for (int v = 0; v < cut->VertexCount(); ++v) {
                const ON_3dPoint p = cut->Vertex(v);
                std::fprintf(f, "%g %g %g %g %d %d %d\n", p.x, p.y, cut->m_T[v].x, cut->m_T[v].y, cut->m_C[v].Red(), cut->m_C[v].Green(), cut->m_C[v].Blue());
            }
            for (int k = 0; k < cut->m_F.Count(); ++k) std::fprintf(f, "%d %d %d %d\n", cut->m_F[k].vi[0], cut->m_F[k].vi[1], cut->m_F[k].vi[2], cut->m_F[k].vi[3]);
            std::fclose(f);
        }
    CHECK(onSeam > 0);
    // Undo brings the mesh back with its own UVs.
    CHECK(s.doc.undo());
    CHECK(s.mesh(id)->m_T.Count() == s.mesh(id)->VertexCount() && s.mesh(id)->m_F.Count() == 16);
}
