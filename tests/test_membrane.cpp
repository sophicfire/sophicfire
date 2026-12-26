// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Membrane (docs/commands/membrane.md): the cloth's balance, its holes, cuts and bridges, the results and the record.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include <unistd.h>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/GenRecord.h"
#include "core/Membrane.h"
#include "core/Picking.h"
#include "core/Tr.h"
#include "testing.h"

namespace {

using namespace dn;

ON_Mesh sheet(int nx, int ny, double cell, ON_3dPoint o = ON_3dPoint::Origin)
{
    ON_Mesh m;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m.SetVertex(m.VertexCount(), o + ON_3dVector(i * cell, j * cell, 0));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) m.SetQuad(m.FaceCount(), j * (nx + 1) + i, j * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i);
    return m;
}
double areaOf(const MembraneShape& s)
{
    double a = 0;
    for (const auto& f : s.faces) {
        a += 0.5 * ON_CrossProduct(s.x[size_t(f[1])] - s.x[size_t(f[0])], s.x[size_t(f[2])] - s.x[size_t(f[0])]).Length();
        a += 0.5 * ON_CrossProduct(s.x[size_t(f[2])] - s.x[size_t(f[0])], s.x[size_t(f[3])] - s.x[size_t(f[0])]).Length();
    }
    return a;
}
void saveObj(const ON_Mesh& m, const char* name)
{
    const char* dir = std::getenv("DNURBS_MEM_OUT");
    if (!dir) return;
    FILE* f = std::fopen((std::string(dir) + "/" + name + ".obj").c_str(), "w");
    if (!f) return;
    for (int i = 0; i < m.VertexCount(); ++i) std::fprintf(f, "v %.6f %.6f %.6f\n", m.Vertex(i).x, m.Vertex(i).y, m.Vertex(i).z);
    for (int i = 0; i < m.FaceCount(); ++i) {
        const auto& F = m.m_F[i];
        if (F.IsQuad()) std::fprintf(f, "f %d %d %d %d\n", F.vi[0] + 1, F.vi[1] + 1, F.vi[2] + 1, F.vi[3] + 1);
        else std::fprintf(f, "f %d %d %d\n", F.vi[0] + 1, F.vi[1] + 1, F.vi[2] + 1);
    }
    std::fclose(f);
}
MembraneShape timed(const MembraneModel& m, const char* what)
{
    const auto t = std::chrono::steady_clock::now();
    auto s = relaxMembrane(m);
    std::printf("  %-10s %zu points, %d steps, %.0f ms, area %.1f\n", what, s.x.size(), s.steps, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(), areaOf(s));
    saveObj(membraneMesh(s), what);
    return s;
}

}  // namespace

// Four corners, two lifted: a saddle, the edges drawn in, symmetric; more elastic draws in more, edge tightness less.
TEST(membrane_1_saddle)
{
    MembraneModel m = membraneOf(sheet(4, 4, 25), 4);
    CHECK(m.faces.size() == 16 && !m.smooth);
    anchorCorners(m);
    CHECK(m.anchors.size() == 4);
    for (auto& a : m.anchors)
        if ((a.at.x > 50) == (a.at.y > 50)) a.at.z = 60;
    m.s.elasticity = 60;
    auto s = timed(m, "saddle");
    for (size_t i = 0; i < 4; ++i) CHECK(s.x[size_t(s.anchorPoint[i])].DistanceTo(m.anchors[i].at) < 1e-9);
    // Its middle is halfway up, and it is the same turned half round.
    ON_3dPoint mid = ON_3dPoint::UnsetPoint;
    double in = 1e9;  // the rim's middle: how far in from x = 0
    for (size_t i = 0; i < s.x.size(); ++i) {
        if (s.rest[i].DistanceTo(ON_3dPoint(50, 50, 0)) < 1e-6) mid = s.x[i];
        if (s.rest[i].DistanceTo(ON_3dPoint(0, 50, 0)) < 1e-6) in = s.x[i].x;
    }
    CHECK(mid.DistanceTo(ON_3dPoint(50, 50, 30)) < 0.2);
    CHECK(in > 3 && in < 45);
    auto drawnIn = [&](double e, double t) {
        MembraneModel k = m;
        k.s.elasticity = e, k.s.tightness = t;
        const auto q = relaxMembrane(k);
        for (size_t i = 0; i < q.x.size(); ++i)
            if (q.rest[i].DistanceTo(ON_3dPoint(0, 50, 0)) < 1e-6) return q.x[i].x;
        return -1.0;
    };
    const double e30 = drawnIn(30, 0), e60 = drawnIn(60, 0), e100 = drawnIn(100, 0), tight = drawnIn(60, 60);
    std::printf("  drawn in: 30 %.1f, 60 %.1f, 100 %.1f; 60 with tight edges %.1f\n", e30, e60, e100, tight);
    CHECK(e30 < e60 && e60 < e100 + 1 && tight < e60);
    std::string why;
    const auto subd = membraneSubD(s, 0, &why);
    CHECK(subd && subd->IsValid());
    const auto solid = membraneSubD(s, 2, &why);
    CHECK(solid && solid->IsValid());
    const ON_Mesh thick = membraneMesh(s, 2);
    CHECK(thick.IsValid() && thick.IsClosed() && thick.IsManifold());
}

// Holes, a cut, an anchor in the middle.
TEST(membrane_2_holes_and_cuts)
{
    MembraneModel m = membraneOf(sheet(4, 4, 25), 4);
    anchorCorners(m);
    for (auto& a : m.anchors)
        if ((a.at.x > 50) == (a.at.y > 50)) a.at.z = 60;
    const auto plain = relaxMembrane(m);
    m.holes[5] = 70, m.holes[10] = 40;
    m.cuts = {{7, 12}, {12, 17}};  // up the middle, through the centre point
    m.anchors.push_back({6, 0.5, 0.5, ON_3dPoint(62, 38, 70)});
    auto s = timed(m, "holes");
    std::set<std::pair<int, int>> rim(s.rim.begin(), s.rim.end());
    CHECK(s.rim.size() == plain.rim.size() + 2 * 4 * 8 + 4 * 8);  // two holes, each side of two cut edges
    CHECK(s.anchorPoint[4] >= 0);
    const ON_Mesh sheet1 = membraneMesh(s);
    CHECK(sheet1.IsValid() && sheet1.IsManifold());
    std::string why;
    CHECK(membraneSubD(s, 0, &why));
    m.holes[5] = 100;
    CHECK(relaxMembrane(m).faces.size() < s.faces.size());
}

// Two cloths bridged into one; a hole joined to another through a tube; a seam held on a curve along a direction.
TEST(membrane_3_bridge)
{
    MembraneModel a = membraneOf(sheet(3, 3, 20), 4), b = membraneOf(sheet(3, 3, 20, ON_3dPoint(0, 0, 80)), 4);
    anchorCorners(a), anchorCorners(b);
    a.holes[4] = 80, b.holes[4] = 80;
    const int df = int(a.faces.size());
    appendMembrane(a, b);
    const EdgeChain r0 = bakeHole(a, 4), r1 = bakeHole(a, 4 + df);
    CHECK(r0.closed && r1.closed && r0.pts.size() == 4);
    std::string why;
    CHECK(bridgeMembrane(a, r0, r1, 3, &why));
    auto s = timed(a, "tube");
    CHECK(membraneMesh(s).IsManifold());
    CHECK(membraneSubD(s, 0, &why));
    // Side by side.
    MembraneModel c = membraneOf(sheet(3, 3, 20), 4), d = membraneOf(sheet(3, 3, 20, ON_3dPoint(100, 0, 20)), 4);
    const int dp = appendMembrane(c, d);
    const EdgeChain e0 = membraneEdgeChain(c, 3, 7), e1 = membraneEdgeChain(c, dp, dp + 4);
    CHECK(e0.pts.size() == 4 && e1.pts.size() == 4 && !e0.closed);
    CHECK(bridgeMembrane(c, e0, e1, 2, &why));
    anchorCorners(c);
    CHECK(c.anchors.size() == 4);
    timed(c, "bridge");
    MembraneModel e = membraneOf(sheet(3, 3, 20), 4);
    MembraneSeam seam;
    seam.chain = membraneEdgeChain(e, 3, 7).pts;
    for (int i = 0; i <= 50; ++i) seam.curve.push_back(ON_3dPoint(70 + 8 * std::sin(i * ON_PI / 50), 60.0 * i / 50, 10)), seam.across.push_back(-ON_3dVector::ZAxis);
    seam.width = 6;
    e.seams = {seam};
    e.anchors = {{6, 0, 1, ON_3dPoint(0, 60, 0)}, {0, 0, 0, ON_3dPoint(0, 0, 0)}};
    const auto q = timed(e, "seam");
    CHECK(q.held.size() == q.x.size());
    CHECK(membraneSubD(q, 0, &why));
}

TEST(membrane_4_record_and_warm)
{
    MembraneModel m = membraneOf(sheet(4, 2, 25), 4);
    anchorCorners(m);
    m.anchors[0].at.z = 30;
    m.holes[2] = 50, m.cuts = {{6, 7}}, m.fixedEdges[{0, 1}] = {ON_3dVector(0, 0, 5), ON_3dVector(0, 0, 0)};
    GenRecord r = membraneRecord(m);
    const auto back = membraneOfRecord(r);
    CHECK(back.points.size() == m.points.size() && back.faces == m.faces && back.holes == m.holes && back.cuts == m.cuts);
    CHECK(back.anchors.size() == 4 && back.fixedEdges.size() == 1 && back.s.density == m.s.density);
    const auto s = relaxMembrane(m);
    auto t = std::chrono::steady_clock::now();
    const auto again = relaxMembrane(m, &s, true);
    std::printf("  again from there: %d steps %.0f ms\n", again.steps, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    double most = 0;
    for (size_t i = 0; i < s.x.size(); ++i) most = std::max(most, s.x[i].DistanceTo(again.x[i]));
    std::printf("  most moved %.3f of 100\n", most);
    MembraneShape on = again;
    for (int k = 0; k < 4; ++k) {
        on = relaxMembrane(m, &on);
        double d = 0;
        for (size_t i = 0; i < s.x.size(); ++i) d = std::max(d, s.x[i].DistanceTo(on.x[i]));
        CHECK(d < 0.2);
    }
    CHECK(most < 1);
}

// Held on an edge of something else, running on smoothly from it, and joined into one object with it.
TEST(membrane_5_joined)
{
    std::string why;
    // A quarter-round vault's edge (at x = 70, running along y), leaving straight down.
    ON_NurbsSurface vault;
    vault.Create(3, false, 4, 4, 4, 4);
    for (int k = 0; k < 2; ++k) vault.MakeClampedUniformKnotVector(k);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            const double a = i / 3.0 * ON_PI / 2;
            vault.SetCV(i, j, ON_3dPoint(70 + 30 - 30 * std::cos(a), 20.0 * j + (j == 1 ? 4 : 0), 10 + 30 * std::sin(a)));
        }
    const auto brep = std::shared_ptr<ON_Brep>(vault.BrepForm());
    int edge = -1;
    for (int e = 0; e < brep->m_E.Count(); ++e)
        if (brep->m_E[e].PointAt(brep->m_E[e].Domain().Mid()).DistanceTo(ON_3dPoint(70, 31, 10)) < 5) edge = e;
    CHECK(edge >= 0);
    auto joined = [&](std::shared_ptr<const ON_Geometry> other, int part, bool mesh, const char* name) {
        MembraneModel m = membraneOf(sheet(3, 3, 20), 4);
        anchorCorners(m);
        MembraneSeam seam;
        CHECK(seamOfEdge(*other, part, seam, &why));
        seam.width = 12, seam.object = 0, seam.part = part;
        CHECK(attachMembrane(m, membraneEdgeChain(m, 3, 7), seam, &why));
        CHECK(m.anchors.size() == 2);
        const auto s = timed(m, name);
        CHECK(s.seamColumns.size() == 1 && s.seamColumns[0].size() == 25);
        // It leaves the way the other surface runs on.
        const auto& c = s.seamColumns[0][12];
        ON_3dVector d = s.x[size_t(c[1])] - s.x[size_t(c[0])];
        d.Unitize();
        std::printf("    leaves %.1f degrees off\n", std::acos(std::min(1.0, d * m.seams[0].across[128])) * 180 / ON_PI);
        CHECK(d * m.seams[0].across[128] > std::cos(20 * ON_PI / 180));
        auto g = joinMembrane(m, s, {other}, mesh, 0.01, &why);
        if (!g) std::printf("    %s: %s\n", name, why.c_str());
        return g;
    };
    const auto one = joined(brep, edge, false, "vault");
    const ON_Brep* b = ON_Brep::Cast(one.get());
    CHECK(b && b->IsValid());
    if (b) {
        int shared = 0;
        for (int e = 0; e < b->m_E.Count(); ++e) shared += b->m_E[e].m_ti.Count() == 2;
        CHECK(b->m_F.Count() == 2 && shared == 1);
    }
    // A SubD and a mesh standing there.
    ON_Mesh wall;
    for (int j = 0; j <= 2; ++j)
        for (int i = 0; i <= 3; ++i) wall.SetVertex(wall.VertexCount(), ON_3dPoint(70 + 4 * j, 20 * i, 10 + 15 * j));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 3; ++i) wall.SetQuad(wall.FaceCount(), j * 4 + i, j * 4 + i + 1, j * 4 + i + 5, j * 4 + i + 4);
    const std::shared_ptr<ON_SubD> subd(ON_SubD::CreateFromMesh(&wall, nullptr, nullptr));
    const SubDIndex index = subdIndex(*subd);
    const auto two = joined(subd, int(index.edgeId(1, 2)), false, "subd");
    const ON_SubD* S = ON_SubD::Cast(two.get());
    CHECK(S && S->IsValid());
    const auto mesh = std::make_shared<ON_Mesh>(wall);
    const auto& top = mesh->Topology();
    int te = -1;
    for (int e = 0; e < top.TopEdgeCount(); ++e) {
        const ON_3dPoint p = top.TopVertexPoint(top.m_tope[e].m_topvi[0]), q = top.TopVertexPoint(top.m_tope[e].m_topvi[1]);
        if (p.z < 11 && q.z < 11 && std::abs(p.y + q.y - 60) < 1) te = e;
    }
    const auto three = joined(mesh, te, true, "mesh");
    const ON_Mesh* M = ON_Mesh::Cast(three.get());
    CHECK(M && M->IsValid() && M->IsManifold());
    if (M) {
        saveObj(*M, "joined");
        int pieces = 0;
        ON_SimpleArray<int> labels;
        pieces = M->GetConnectedComponents(true, true, labels);
        CHECK(pieces == 1);
    }
}

// ---- the command

namespace {
struct Run {
    Document doc;
    CommandRunner run{doc};
    std::vector<ObjectId> made() const
    {
        std::vector<ObjectId> o;
        for (const auto& x : doc.objects())
            if (x.name == "Membrane") o.push_back(x.id);
        return o;
    }
    // With `id` selected (0: as it is), then the words; the settings that are remembered first.
    void on(ObjectId id, const std::vector<std::string>& words, const std::string& args = {})
    {
        if (id) doc.setSelection({id});
        run.start("Membrane", args);
        for (const auto& w : words) run.typed(w);
    }
    std::string option(const std::string& n) const
    {
        for (const auto& o : run.prompt().options)
            if (o.name == n) return o.value;
        return "-";
    }
};
const std::vector<std::string> kPlain = {"Density=4", "Elasticity=40", "EdgeTightness=0", "MinNeck=20", "HoleSize=60", "Output=SubD", "Thickness=0", "KeepObject=No", "SnapToNodes=Yes", "Tool=Anchor"};
std::vector<std::string> with(std::vector<std::string> more)
{
    auto w = kPlain;
    w.insert(w.end(), more.begin(), more.end());
    return w;
}
}  // namespace

TEST(membrane_6_command_and_editing_again)
{
    Run r;
    const auto id = r.doc.add(sheet(4, 4, 25));
    r.on(id, with({"50,50,0"}));
    CHECK(r.run.active() && r.run.prompt().panel);
    CHECK(r.run.preview(ON_3dPoint::UnsetPoint).moreHandles.size() == 10);  // five anchors, each with its arrow
    // The middle one dragged up by its arrow.
    const auto hs = r.run.preview(ON_3dPoint::UnsetPoint).moreHandles;
    const ON_3dPoint tip = hs.back().tip;
    const int count = int(r.run.prompt().moreHandles.size());
    CHECK(count == 10);
    auto drag = [&](int part, const ON_3dPoint& at) {
        r.run.setCursorRay(ON_Line(at + ON_3dVector(0, -100, 0), at), [](const ON_3dPoint&) { return 0.1; });
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part, in.text = "arrow 9";
        r.run.input(in);
    };
    drag(0, tip), drag(1, tip + ON_3dVector(0, 0, 20)), drag(1, tip + ON_3dVector(0, 0, 40)), drag(2, tip + ON_3dVector(0, 0, 40));
    CHECK(std::abs(r.run.preview(ON_3dPoint::UnsetPoint).moreHandles.back().base.z - 40) < 1);
    r.run.typed("");
    CHECK(!r.run.active());
    auto m = r.made();
    CHECK(m.size() == 1 && r.doc.find(id)->hidden);
    if (m.size() != 1) return;
    {
        const auto* sd = ON_SubD::Cast(r.doc.find(m[0])->geometry.get());
        double top = -1e9, net = -1e9;
        for (const ON_SubDVertex* v = sd ? sd->FirstVertex() : nullptr; v; v = v->m_next_vertex)
            top = std::max(top, v->SurfacePoint().z), net = std::max(net, v->ControlNetPoint().z);
        std::printf("  surface %.3f, net %.3f, box %.3f\n", top, net, sd ? sd->BoundingBox().m_max.z : 0);
        CHECK(std::abs(top - 40) < 0.01);
    }

    // Again: its settings are there; changed, replaced; undone in one step.
    r.on(0, {}, std::to_string(m[0]));
    CHECK(r.run.active() && r.option("Elasticity") == "40" && r.option("Density") == "4");
    r.run.typed("Elasticity=80");
    r.run.typed("");
    CHECK(r.made().size() == 1);
    r.doc.undo();
    CHECK(r.made().size() == 1);
    r.on(0, {}, std::to_string(r.made()[0]));
    CHECK(r.option("Elasticity") == "40");
    r.run.input(dn::Input::escape());
    CHECK(!r.run.active() && r.made().size() == 1 && !r.doc.find(r.made()[0])->hidden);

    // Moved: edited where it is. Saved and read back: edited there too.
    r.doc.setSelection({r.made()[0]});
    r.run.start("Move", "");
    r.run.typed("0,0,0"), r.run.typed("0,0,100");
    r.on(0, {"Output=Mesh", ""}, std::to_string(r.made()[0]));
    CHECK(r.made().size() == 1 && std::abs(r.doc.find(r.made()[0])->geometry->BoundingBox().m_min.z - 100) < 1);
    CHECK(ON_Mesh::Cast(r.doc.find(r.made()[0])->geometry.get()));
    const std::string file = (std::filesystem::temp_directory_path() / ("membrane_" + std::to_string(::getpid()) + ".3dm")).string();
    CHECK(dn::write3dm(r.doc, file));
    Run q;
    CHECK(dn::read3dm(q.doc, file));
    std::filesystem::remove(file);
    CHECK(q.made().size() == 1);
    if (q.made().empty()) return;
    q.on(0, {}, std::to_string(q.made()[0]));
    CHECK(q.run.active() && q.option("Elasticity") == "40");
    q.run.typed("ClearAnchors");
    q.run.typed("Undo");
    q.run.typed("");
    CHECK(q.made().size() == 1 && std::abs(q.doc.find(q.made()[0])->geometry->BoundingBox().m_min.z - 100) < 1);
}

TEST(membrane_7_tools)
{
    Run r;
    const auto a = r.doc.add(sheet(5, 5, 20)), b = r.doc.add(sheet(5, 5, 20, ON_3dPoint(0, 0, 50)));
    r.doc.setSelection({a, b});
    // A hole in each, bridged: one cloth. An outer edge held, a cut.
    r.on(0, with({"Tool=Hole", "50,50,0", "50,50,50", "Tool=Bridge", "44,50,0", "44,50,50", "Tool=HoldEdge", "WholeEdge=Yes", "50,0,0", "WholeEdge=No", "Tool=Cut", "80,50,0", ""}));
    CHECK(!r.run.active() && r.made().size() == 1);
    if (r.made().empty()) return;
    const auto* s = ON_SubD::Cast(r.doc.find(r.made()[0])->geometry.get());
    CHECK(s && s->IsValid());
    CHECK(std::abs(r.doc.find(r.made()[0])->geometry->BoundingBox().m_max.z - 50) < 1);

    // Attached to a wall's edge and joined with it.
    Run w;
    const auto cloth = w.doc.add(sheet(4, 4, 25));
    ON_PlaneSurface p(ON_Plane(ON_3dPoint(100, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis));
    p.SetExtents(0, ON_Interval(0, 100), true), p.SetExtents(1, ON_Interval(0, 60), true);
    std::unique_ptr<ON_Brep> wall(p.BrepForm());
    const auto wid = w.doc.add(*wall);
    int edge = -1;
    for (int i = 0; i < wall->m_E.Count(); ++i)
        if (std::abs(wall->m_E[i].PointAt(wall->m_E[i].Domain().Mid()).z) < 1e-9) edge = i;
    w.on(cloth, with({"Density=8", "Tool=Attach", "100,50,0"}));
    w.run.input(dn::Input::pickedEdge(wid, edge, ON_3dPoint(100, 50, 0)));
    CHECK(w.option("Join") != "-");
    w.run.typed("Join=Yes");
    w.run.typed("");
    CHECK(!w.run.active() && w.made().size() == 1);
    if (w.made().empty()) return;
    const auto* joined = ON_Brep::Cast(w.doc.find(w.made()[0])->geometry.get());
    CHECK(joined && joined->m_F.Count() >= 2 && joined->IsValid());
    CHECK(w.doc.find(wid)->hidden);
}

TEST(membrane_8_asks_before_it_is_reshaped)
{
    Run r;
    const auto id = r.doc.add(sheet(4, 4, 25));
    r.on(id, with({""}));
    CHECK(r.made().size() == 1);
    if (r.made().empty()) return;
    const auto m = r.made()[0];
    auto kept = [&] { return dn::hasGenRecord(*r.doc.find(m)->geometry); };
    CHECK(kept());
    r.doc.setSelection({m});
    r.run.start("PointsOn", "");
    CHECK(r.run.active());
    r.run.typed("");  // left as it is
    CHECK(!r.run.active() && kept());
    r.doc.setSelection({m});
    r.run.start("PointsOn", "");
    r.run.typed("Convert");
    CHECK(!kept());
    r.run.input(dn::Input::escape());
    while (!kept() && r.doc.undo()) {}
    CHECK(kept());
    // Moving it never asks.
    r.doc.setSelection({m});
    r.run.start("Move", "");
    r.run.typed("0,0,0"), r.run.typed("10,0,0");
    CHECK(kept());
}

// A click goes to the coarse net's nearest crossing, where the cloth is there now; off, where it was clicked.
TEST(membrane_9_anchors_at_crossings)
{
    Run r;
    r.on(r.doc.add(sheet(4, 4, 25)), with({}));
    auto at = [&] { return r.run.preview(ON_3dPoint::UnsetPoint).moreHandles.back().base; };
    auto click = [&](double x, double y) {
        r.run.setCursorRay(ON_Line(ON_3dPoint(x, y, 200), ON_3dPoint(x, y, 0)), [](const ON_3dPoint&) { return 0.1; });
        r.run.input(dn::Input::picked(ON_3dPoint::UnsetPoint));
    };
    click(57, 55);
    CHECK(r.run.prompt().moreHandles.size() == 10);
    CHECK(at().DistanceTo(ON_3dPoint(50, 50, 0)) < 0.2);
    click(56, 44);  // the same crossing: said, nothing added
    CHECK(r.run.prompt().moreHandles.size() == 10);
    r.run.typed("SnapToNodes=No");
    click(57, 59);
    CHECK(r.run.prompt().moreHandles.size() == 12);
    CHECK(at().DistanceTo(ON_3dPoint(57, 59, 0)) < 0.01);
    r.run.typed("SnapToNodes=Yes");
    r.run.input(dn::Input::escape());
}

// Seen at a slant with the net flat on the construction plane: a click on the rim of the drawn-in cloth takes the rim's
// crossing there, not what lies under the point the same ray meets on the plane.
TEST(membrane_10_clicks_take_what_is_under_the_cursor)
{
    Run r;
    r.on(r.doc.add(sheet(8, 8, 12.5)), with({"100,100,60", "0,0,60"}));
    // (Those two corners have anchors already: said, nothing added.)
    CHECK(r.run.prompt().moreHandles.size() == 8);
    const auto corner = r.run.prompt().moreHandles[0].base;
    r.run.setCursorRay(ON_Line(corner + ON_3dVector(0, -200, 5), corner + ON_3dVector(0, 0, 5)), [](const ON_3dPoint&) { return 0.1; });
    auto drag = [&](int part, const ON_3dPoint& at) {
        r.run.setCursorRay(ON_Line(at + ON_3dVector(0, -300, 0), at), [](const ON_3dPoint&) { return 0.1; });
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part, in.text = "arrow 1";
        r.run.input(in);
    };
    const ON_3dPoint tip = r.run.prompt().moreHandles[1].tip;
    drag(0, tip), drag(1, tip + ON_3dVector(0, 0, 60)), drag(2, tip + ON_3dVector(0, 0, 60));
    MembraneModel m = membraneOf(sheet(8, 8, 12.5), 4);
    anchorCorners(m);
    for (auto& a : m.anchors)
        if (a.at.DistanceTo(corner) < 1e-6) a.at.z += 60;
    m.s.density = 4, m.s.elasticity = 40;
    const auto s = relaxMembrane(m);
    int tried = 0;
    for (size_t i = 0; i < s.x.size(); ++i) {
        const ON_3dPoint q = s.rest[i];
        const bool rim = q.y < 1e-9 || q.x < 1e-9 || q.y > 100 - 1e-9 || q.x > 100 - 1e-9;
        if (!rim || std::fmod(q.x + 1e-9, 12.5) > 1e-6 || std::fmod(q.y + 1e-9, 12.5) > 1e-6 || s.held[i]) continue;
        const ON_3dPoint eye(400, -300, 350);
        const ON_Line ray(eye, s.x[i]);
        const ON_3dPoint flat = eye + (s.x[i] - eye) * (eye.z / (eye.z - s.x[i].z));
        r.run.setCursorRay(ray, [](const ON_3dPoint&) { return 0.3; });
        r.run.input(dn::Input::picked(flat));
        const auto h = r.run.prompt().moreHandles;
        CHECK(h.size() == 10);
        if (h.size() == 10) CHECK(h.back().base.DistanceTo(s.x[i]) < 1.5);
        r.run.typed("Undo");
        ++tried;
    }
    CHECK(tried == 28);
    r.run.input(dn::Input::escape());
}

// Add, then a second piece is drawn: the first is kept with its anchors, and the command comes back with the new one.
TEST(membrane_11_drawing_the_piece_to_add)
{
    Run r;
    const auto a = r.doc.add(sheet(5, 5, 20));
    r.on(a, with({"40,40,0", "Add"}));
    r.run.typed("MeshPlane");  // typed at the command line, or a button
    CHECK(r.made().size() == 1 && r.run.active());
    if (r.made().empty()) return;
    CHECK(!r.doc.find(r.made()[0])->hidden);
    for (const char* w : {"XFaces=5", "YFaces=5", "0,0,50", "100,100,50"}) r.run.typed(w);
    CHECK(r.run.active() && std::string(r.run.runningName()) == "Membrane");
    CHECK(r.doc.selected().size() == 1);
    // Moved before it is taken in: it comes back again.
    r.run.start("Move", "");
    r.run.typed("0,0,0"), r.run.typed("0,0,10");
    CHECK(std::string(r.run.runningName()) == "Membrane" && r.doc.selected().size() == 1);
    r.run.typed("");  // taken in
    CHECK(r.option("Tool") == "Anchor" && r.run.prompt().moreHandles.size() == 2 * (5 + 4));
    for (const char* w : {"Tool=Hole", "50,50,0", "50,50,60", "Tool=Bridge", "44,50,0", "44,50,60", ""}) r.run.typed(w);
    CHECK(!r.run.active() && r.made().size() == 1);
    if (!r.made().empty()) CHECK(std::abs(r.doc.find(r.made()[0])->geometry->BoundingBox().m_max.z - 60) < 1);

    // With nothing done to it yet and no Add: another command cancels it, and the mesh is there again.
    Run q;
    const auto b = q.doc.add(sheet(4, 4, 25));
    q.on(b, with({}));
    CHECK(q.doc.find(b)->hidden);
    q.run.start("Line", "");
    CHECK(q.made().empty() && !q.doc.find(b)->hidden);
    q.run.input(dn::Input::escape());
    // In the middle of a step of its own too (Attach waiting for the other edge).
    q.on(b, with({"Tool=Attach", "0,50,0"}));
    q.run.start("Line", "");
    CHECK(!q.doc.find(b)->hidden);
    q.run.input(dn::Input::escape());
    // Anchors added: kept.
    q.on(b, with({"50,50,0"}));
    q.run.start("Line", "");
    CHECK(q.made().size() == 1);
    q.run.input(dn::Input::escape());
    CHECK(!q.run.active());
    if (q.made().empty()) return;
    // The Esc key goes one step back.
    q.on(0, {"Add"}, std::to_string(q.made()[0]));
    q.run.escapeKey();
    CHECK(q.run.active() && q.option("Tool") != "-");
    q.run.escapeKey();
    CHECK(!q.run.active() && q.made().size() == 1 && !q.doc.find(q.made()[0])->hidden);
}
// Bridge by sections: those clicked on one edge and on the other; WholeEdge takes the edges whole, as a hole always is.
TEST(membrane_12_bridge_by_sections)
{
    Run r;
    const auto a = r.doc.add(sheet(4, 4, 25)), b = r.doc.add(sheet(4, 4, 25, ON_3dPoint(150, 0, 0)));
    r.doc.setSelection({a, b});
    r.run.start("Membrane", "");
    for (const char* w : {"Density=4", "Elasticity=0", "EdgeTightness=0", "MinNeck=0", "SnapToNodes=Yes", "Tool=Bridge", "WholeEdge=No"}) r.run.typed(w);
    CHECK(r.option("MakeBridge") == "-" && r.option("WholeEdge") == "No");
    for (const char* w : {"100,40,0", "100,60,0"}) r.run.typed(w);
    CHECK(r.option("MakeBridge").empty());
    r.run.typed("");  // one edge only: goes on
    CHECK(r.run.active() && r.option("MakeBridge").empty());
    for (const char* w : {"150,30,0", "150,90,0"}) r.run.typed(w);
    r.run.typed("");  // two runs on the second edge
    CHECK(r.run.active() && r.option("MakeBridge").empty());
    for (const char* w : {"150,90,0", "150,60,0", ""}) r.run.typed(w);  // clicked again: let go
    CHECK(r.option("MakeBridge") == "-");
    r.run.typed("");
    CHECK(!r.run.active() && r.made().size() == 1);
    if (r.made().empty()) return;
    auto model = [&] { return membraneOfRecord(*genRecordOf(*r.doc.find(r.made()[0])->geometry)); };
    CHECK(model().faces.size() == 32 + 2 * 2);  // two sections wide, 50 across
    // The section beside them, taken back, then the edges whole: one side is still open.
    r.run.start("Undo", "");
    r.doc.setSelection({a, b});
    r.run.start("Membrane", "");
    for (const char* w : {"Tool=Bridge", "100,40,0", "Undo"}) r.run.typed(w);
    CHECK(r.option("MakeBridge") == "-");
    for (const char* w : {"WholeEdge=Yes", "100,40,0", "150,40,0", ""}) r.run.typed(w);
    CHECK(!r.run.active() && r.made().size() == 1);
    if (!r.made().empty()) CHECK(model().faces.size() == 32 + 4 * 2);
    r.doc.setSelection({});
    r.run.start("Membrane", "");
    r.run.typed("WholeEdge=No");
    r.run.input(dn::Input::escape());
}

// The user, 2026-12-13: Cmd+Z went back all the way to the plane. Steps done by hand are steps of the model's Undo too.
TEST(membrane_13_undo_step_by_step)
{
    Run r;
    const auto plane = r.doc.add(sheet(8, 8, 12.5));
    const size_t steps = r.doc.undoCount();
    r.on(plane, kPlain);
    auto click = [&](double x, double y) {
        r.run.setCursorRay(ON_Line(ON_3dPoint(x, y, 500), ON_3dPoint(x, y, 0)), [](const ON_3dPoint&) { return 0.1; });
        r.run.input(dn::Input::picked(ON_3dPoint(x, y, 0)));
    };
    click(50, 50), click(25, 25), click(75, 25);
    CHECK(r.run.prompt().moreHandles.size() == 14);
    r.run.typed("Undo");
    CHECK(r.run.prompt().moreHandles.size() == 12 && r.option("Redo").empty());
    r.run.typed("Redo");
    CHECK(r.run.prompt().moreHandles.size() == 14 && r.option("Redo") == "-");
    // A number changed over and over is one step.
    for (const char* w : {"Elasticity=41", "Elasticity=45", "Elasticity=60"}) r.run.typed(w);
    r.run.typed("Undo");
    CHECK(r.option("Elasticity") == "40" && r.run.prompt().moreHandles.size() == 14);
    r.run.typed("");
    CHECK(!r.run.active() && r.made().size() == 1);
    if (r.made().empty()) return;
    const auto id = r.made()[0];
    auto anchors = [&] { return membraneOfRecord(*genRecordOf(*r.doc.find(id)->geometry)).anchors.size(); };
    CHECK(anchors() == 7);
    CHECK(r.doc.undo() && r.doc.find(id) && anchors() == 6);
    CHECK(r.doc.undo() && r.doc.find(id) && anchors() == 5);
    while (r.doc.undoCount() > steps && r.doc.undo()) {}
    CHECK(r.made().empty() && r.doc.find(plane) && !r.doc.find(plane)->hidden);
}

// The user, 2026-12-13: the edges of a cut could not be bridged.
TEST(membrane_14_bridge_from_a_cut)
{
    Run r;
    const auto a = r.doc.add(sheet(4, 4, 25)), b = r.doc.add(sheet(4, 4, 25, ON_3dPoint(0, 0, 80)));
    r.doc.setSelection({a, b});
    r.run.start("Membrane", "");
    for (const char* w : {"Density=4", "Elasticity=0", "EdgeTightness=0", "MinNeck=0", "SnapToNodes=Yes", "WholeEdge=No", "Tool=Cut"}) r.run.typed(w);
    auto click = [&](double x, double y, double z) {  // seen from above, or from below for the lower one
        const double from = z > 40 ? 500 : -500;
        r.run.setCursorRay(ON_Line(ON_3dPoint(x, y, from), ON_3dPoint(x, y, z)), [](const ON_3dPoint&) { return 0.1; });
        r.run.input(dn::Input::picked(ON_3dPoint(x, y, 0)));
    };
    for (double z : {0.0, 80.0}) click(50, 37.5, z), click(50, 62.5, z);
    r.run.typed("Tool=Bridge");
    for (double z : {0.0, 80.0}) click(35, 40, z), click(35, 60, z);  // the same side of both (the cut opens a little)
    CHECK(r.option("MakeBridge").empty());
    r.run.typed("");
    CHECK(r.option("MakeBridge") == "-");
    r.run.typed("");
    CHECK(!r.run.active() && r.made().size() == 1);
    if (r.made().empty()) return;
    const auto m = membraneOfRecord(*genRecordOf(*r.doc.find(r.made()[0])->geometry));
    CHECK(m.cuts.empty() && m.faces.size() > 32 && m.points.size() >= 52);
    std::map<std::pair<int, int>, int> use;
    for (const auto& f : m.faces)
        for (size_t k = 0; k < 4; ++k) ++use[MembraneModel::key(f[k], f[(k + 1) % 4])];
    int open = 0, over = 0;
    for (const auto& [e, n] : use) open += n == 1, over += n > 2;
    CHECK(over == 0 && open > 32);
}

// The user, 2026-12-13: closed shapes and tubes made poor membranes. What holds them to begin with.
TEST(membrane_15_closed_shapes_and_tubes)
{
    // A tube or cylinder of `n` sides, two faces high; capped with fans or open.
    auto tube = [](int n, bool caps) {
        ON_Mesh m;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < n; ++i) m.SetVertex(m.VertexCount(), ON_3dPoint(40 * std::cos(2 * ON_PI * i / n), 40 * std::sin(2 * ON_PI * i / n), 50 * j));
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < n; ++i) m.SetQuad(m.FaceCount(), j * n + i, j * n + (i + 1) % n, (j + 1) * n + (i + 1) % n, (j + 1) * n + i);
        if (!caps) return m;
        m.SetVertex(3 * n, ON_3dPoint(0, 0, 0)), m.SetVertex(3 * n + 1, ON_3dPoint(0, 0, 100));
        for (int i = 0; i < n; ++i) m.SetTriangle(m.FaceCount(), (i + 1) % n, i, 3 * n), m.SetTriangle(m.FaceCount(), 2 * n + i, 2 * n + (i + 1) % n, 3 * n + 1);
        return m;
    };
    auto cube = [](bool lid) {
        SubDNet net;
        std::map<std::array<int, 3>, int> at;
        auto p = [&](int x, int y, int z) {
            const auto [it, fresh] = at.emplace(std::array<int, 3>{x, y, z}, int(net.pts.size()));
            if (fresh) net.pts.push_back(ON_3dPoint(x * 40, y * 40, z * 40));
            return it->second;
        };
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b) {
                net.faces.push_back({p(a, b, 0), p(a, b + 1, 0), p(a + 1, b + 1, 0), p(a + 1, b, 0)});
                if (lid) net.faces.push_back({p(a, b, 2), p(a + 1, b, 2), p(a + 1, b + 1, 2), p(a, b + 1, 2)});
                net.faces.push_back({p(a, 0, b), p(a + 1, 0, b), p(a + 1, 0, b + 1), p(a, 0, b + 1)});
                net.faces.push_back({p(a, 2, b), p(a, 2, b + 1), p(a + 1, 2, b + 1), p(a + 1, 2, b)});
                net.faces.push_back({p(0, a, b), p(0, a, b + 1), p(0, a + 1, b + 1), p(0, a + 1, b)});
                net.faces.push_back({p(2, a, b), p(2, a + 1, b), p(2, a + 1, b + 1), p(2, a, b + 1)});
            }
        ON_Mesh m;
        for (const auto& q : net.pts) m.SetVertex(m.VertexCount(), q);
        for (const auto& f : net.faces) m.SetQuad(m.FaceCount(), f[0], f[1], f[2], f[3]);
        return m;
    };
    auto shaped = [](const ON_Mesh& mesh, bool smooth, size_t anchors, size_t edges) {
        MembraneModel m = membraneOf(mesh, 4);
        m.smooth = smooth;
        anchorCorners(m);
        CHECK(m.anchors.size() == anchors && m.fixedEdges.size() == edges);
        return relaxMembrane(m);
    };
    for (bool smooth : {false, true})
        for (bool caps : {false, true}) {
            const auto s = shaped(tube(8, caps), smooth, 0, caps ? 32 : 16);  // (with triangles every face is divided once first)
            ON_BoundingBox b;
            double waist = 1e300, cap = 0;
            for (const auto& x : s.x) {
                b.Set(x, true);
                if (std::abs(x.z - 50) < 5) waist = std::min(waist, std::hypot(x.x, x.y));
                if (caps && std::hypot(x.x, x.y) < 1) cap = std::max(cap, std::min(std::abs(x.z), std::abs(x.z - 100)));
            }
            CHECK(std::abs(b.m_min.z) < 1e-6 && std::abs(b.m_max.z - 100) < 1e-6);  // the rims where they were
            CHECK(waist > 12 && waist < 36 && cap < 1e-6);                            // a waist, flat caps
            CHECK(std::abs(b.m_max.x + b.m_min.x) < 0.5 && std::abs(b.m_max.y + b.m_min.y) < 0.5);
        }
    for (bool smooth : {false, true})
        for (bool lid : {true, false}) {
            const auto s = shaped(cube(lid), smooth, 8, 0);
            ON_BoundingBox b;
            for (const auto& x : s.x) b.Set(x, true);
            CHECK(b.m_min.DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-6 && b.m_max.DistanceTo(ON_3dPoint(80, 80, 80)) < 1e-6);
        }
    shaped(tube(6, true), false, 12, 0);  // a hexagonal prism: its corners
}

// The user, 2026-12-13: HoldEdge by sections too; and lines inside.
TEST(membrane_16_hold_by_sections)
{
    Run r;
    r.on(r.doc.add(sheet(4, 4, 25)), with({"WholeEdge=No", "Tool=HoldEdge", "40,0,0", "60,0,0", "40,50,0"}));
    auto model = [&] { return membraneOfRecord(*genRecordOf(*r.doc.find(r.made()[0])->geometry)); };
    CHECK(r.option("WholeEdge") == "No");
    r.run.typed("60,0,0");  // let go again
    r.run.typed("");
    CHECK(r.made().size() == 1);
    if (r.made().empty()) return;
    CHECK(model().fixedEdges.size() == 2);
    r.run.start("Undo", "");
    r.on(r.doc.objects()[0].id, with({"Tool=HoldEdge", "WholeEdge=Yes", "40,0,0", "40,50,0", "WholeEdge=No", ""}));
    CHECK(r.made().size() == 1 && model().fixedEdges.size() == 8);
}

// Round rims held all along or at their points only, switched back and forth; a moved anchor stays where it is.
TEST(membrane_17_rims_along_or_at_points)
{
    ON_Mesh tube;
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 8; ++i) tube.SetVertex(tube.VertexCount(), ON_3dPoint(40 * std::cos(ON_PI * i / 4), 40 * std::sin(ON_PI * i / 4), 50 * j));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 8; ++i) tube.SetQuad(tube.FaceCount(), j * 8 + i, j * 8 + (i + 1) % 8, (j + 1) * 8 + (i + 1) % 8, (j + 1) * 8 + i);
    Run r;
    r.on(r.doc.add(tube), with({"HoldRims=Yes"}));
    CHECK(r.option("HoldRims") == "Yes" && r.run.prompt().moreHandles.empty());
    r.run.typed("HoldRims=No");
    CHECK(r.option("HoldRims") == "No" && r.run.prompt().moreHandles.size() == 32);
    r.run.typed("HoldRims=Yes");
    CHECK(r.run.prompt().moreHandles.empty());
    r.run.typed("HoldRims=No");
    r.run.typed("Undo");
    CHECK(r.option("HoldRims") == "No" || r.option("HoldRims") == "Yes");
    r.run.typed("HoldRims=No");
    r.run.typed("");
    CHECK(r.made().size() == 1);
    if (r.made().empty()) return;
    const auto m = membraneOfRecord(*genRecordOf(*r.doc.find(r.made()[0])->geometry));
    CHECK(m.anchors.size() == 16 && m.fixedEdges.empty());
    r.run.start("Membrane", "");
    r.run.typed("HoldRims=Yes");
    r.run.input(dn::Input::escape());
}

// The user, 2026-12-13: faces side by side opened as one large hole; and all of a flat part at once.
TEST(membrane_18_one_large_hole)
{
    auto loops = [](const MembraneShape& s) {  // the open edges' loops
        std::map<int, int> to;
        for (const auto& [a, b] : s.rim) to[a] = b;
        size_t n = 0;
        std::set<int> seen;
        for (const auto& [a, b] : to)
            if (!seen.count(a)) {
                ++n;
                for (int v = a; seen.insert(v).second && to.count(v);) v = to[v];
            }
        return n;
    };
    for (bool smooth : {false, true}) {
        MembraneModel m = membraneOf(sheet(5, 5, 20), 4);
        m.smooth = smooth;
        anchorCorners(m);
        for (int f : {6, 7, 8, 11, 12, 13}) m.holes[f] = 60;  // three by two inside
        m.holes[16] = 60;                                     // and one more: an L
        const auto s = relaxMembrane(m);
        CHECK(loops(s) == 2);
        double inside = 0;
        for (const auto& f : s.faces)
            for (int i : f)
                if (const ON_3dPoint q = s.rest[size_t(i)]; !smooth && q.x > 24.1 && q.x < 75.9 && q.y > 24.1 && q.y < 55.9) inside += 1;
        CHECK(inside == 0);
        MembraneModel apart = m;
        apart.joinHoles = false;
        CHECK(loops(relaxMembrane(apart)) == 8);
        // Into the cage, for a bridge: a rim of one loop, the faces around it whole, anchors still on their corners.
        const size_t faces = m.faces.size();
        std::map<int, int> to;
        const EdgeChain c = bakeHole(m, 6, &to);
        CHECK(c.closed && c.pts.size() >= 10 && m.holes.empty() && m.faces.size() > faces - 7 && to[0] == 0);
        CHECK(m.anchors.size() == 4);
        for (const auto& a : m.anchors) {
            const auto& q = m.faces[size_t(a.face)];
            CHECK(m.points[size_t(q[size_t(a.v > 0.5 ? (a.u > 0.5 ? 2 : 3) : (a.u > 0.5 ? 1 : 0))])].DistanceTo(a.at) < 1e-9);
        }
        CHECK(loops(relaxMembrane(m)) == 2);
    }
    // In the command: two sheets, a large hole in each, bridged.
    Run r;
    const auto a = r.doc.add(sheet(5, 5, 20)), b = r.doc.add(sheet(5, 5, 20, ON_3dPoint(0, 0, 60)));
    r.doc.setSelection({a, b});
    r.run.start("Membrane", "");
    for (const char* w : {"Density=4", "Elasticity=0", "EdgeTightness=0", "MinNeck=0", "HoleSize=60", "Tool=Hole", "JoinHoles=Yes", "WholeFace=No", "30,50,0", "50,50,0", "30,50,60", "50,50,60", "Tool=Bridge", "WholeEdge=No", "24,50,0", "24,50,60"})
        r.run.typed(w);
    r.run.typed("");
    CHECK(!r.run.active() && r.made().size() == 1);
    if (r.made().empty()) return;
    const auto m = membraneOfRecord(*genRecordOf(*r.doc.find(r.made()[0])->geometry));
    CHECK(m.holes.empty() && loops(relaxMembrane(m)) == 2);
}

// The user, 2026-12-14: the finished membrane keeps the coarse net's lines it was shaped with, not only its rim.
TEST(membrane_19_result_keeps_its_lines)
{
    for (const char* output : {"SubD", "Mesh"})
        for (const char* thick : {"0", "2"}) {
            Run r;
            r.on(r.doc.add(sheet(3, 3, 20)), {});
            for (const char* w : {"Density=4", "Elasticity=30", "EdgeTightness=0", "MinNeck=0"}) r.run.typed(w);
            r.run.typed("ResultDensity=4");
            r.run.typed(std::string("Output=") + output);
            r.run.typed(std::string("Thickness=") + thick);
            r.run.typed("");
            CHECK(r.made().size() == 1);
            if (r.made().empty()) continue;
            auto g = r.doc.find(r.made()[0])->geometry;
            const auto rec = genRecordOf(*g);
            CHECK(rec && rec->value("lines") > 0);
            if (!rec) continue;
            // Four lines each way, four pieces in each of their three spans; on both sides of a thick one.
            CHECK(rec->numbers.back().size() == 2 * 96 * size_t(*thick == '2' ? 2 : 1));
            const auto m = membraneOfRecord(*rec);
            CHECK(m.faces.size() == 9 && m.seams.empty());
            auto pieces = [](const std::shared_ptr<const ON_Geometry>& x) { return cachedSubDRim(x)->size(); };
            std::shared_ptr<ON_Geometry> plain(g->Duplicate()), away(g->Duplicate());
            removeGenRecord(*plain);
            CHECK(pieces(g) >= 96 && pieces(g) > pieces(plain));
            away->Translate(ON_3dVector(100, 0, 0));
            CHECK(pieces(away) == pieces(g));
        }
}

// The user, 2026-12-14: where a bridge met a tube the corners turning inwards were anchored and pulled small spikes.
TEST(membrane_20_corners_turning_inwards_are_not_held)
{
    // An L of three cubes' outsides, faces out or in: ten corners turn outwards, the two on the inner edge do not.
    for (bool inside : {false, true}) {
        MembraneModel m;
        auto at = [](int x, int y, int z) { return z * 9 + y * 3 + x; };
        for (int z = 0; z < 2; ++z)
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x) m.points.emplace_back(10.0 * x, 10.0 * y, 10.0 * z);
        auto full = [](int x, int y, int z) { return z == 0 && ((x == 0 && (y == 0 || y == 1)) || (x == 1 && y == 0)); };
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x) {
                if (!full(x, y, 0)) continue;
                m.faces.push_back({at(x, y, 0), at(x, y + 1, 0), at(x + 1, y + 1, 0), at(x + 1, y, 0)});
                m.faces.push_back({at(x, y, 1), at(x + 1, y, 1), at(x + 1, y + 1, 1), at(x, y + 1, 1)});
                if (!full(x + 1, y, 0)) m.faces.push_back({at(x + 1, y, 0), at(x + 1, y + 1, 0), at(x + 1, y + 1, 1), at(x + 1, y, 1)});
                if (!full(x - 1, y, 0)) m.faces.push_back({at(x, y, 0), at(x, y, 1), at(x, y + 1, 1), at(x, y + 1, 0)});
                if (!full(x, y + 1, 0)) m.faces.push_back({at(x, y + 1, 0), at(x, y + 1, 1), at(x + 1, y + 1, 1), at(x + 1, y + 1, 0)});
                if (!full(x, y - 1, 0)) m.faces.push_back({at(x, y, 0), at(x + 1, y, 0), at(x + 1, y, 1), at(x, y, 1)});
            }
        if (inside)
            for (auto& f : m.faces) std::reverse(f.begin(), f.end());
        anchorCorners(m);
        if (m.anchors.size() != 10) std::printf("  %zu anchors\n", m.anchors.size());
        CHECK(m.anchors.size() == 10);
        for (const auto& a : m.anchors) CHECK(a.at.DistanceTo(ON_3dPoint(10, 10, 0)) > 1 && a.at.DistanceTo(ON_3dPoint(10, 10, 10)) > 1);
    }
}

// The user, 2026-12-14: the finished SubD was divided as finely as the cloth, so its flat and smooth views looked the same.
TEST(membrane_21_the_subd_has_few_faces_and_keeps_the_shape)
{
    for (int kind = 0; kind < 2; ++kind) {
        MembraneModel m;
        if (kind == 0) {
            m = membraneOf(sheet(4, 4, 25), 4);
            for (auto& p : m.points) p.z = 0.004 * (p.x - 50) * (p.y - 50) * 4;
        } else {
            ON_Mesh tube;  // eight round, four high
            for (int j = 0; j <= 4; ++j)
                for (int i = 0; i < 8; ++i) tube.SetVertex(j * 8 + i, ON_3dPoint(40 * std::cos(i * ON_PI / 4), 40 * std::sin(i * ON_PI / 4), 30 * j));
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 8; ++i) tube.SetQuad(tube.FaceCount(), j * 8 + i, j * 8 + (i + 1) % 8, (j + 1) * 8 + (i + 1) % 8, (j + 1) * 8 + i);
            m = membraneOf(tube, 4);
        }
        m.s.density = 8;
        anchorCorners(m);
        if (kind) holdRings(m, false);
        const MembraneShape s = relaxMembrane(m);
        double last = 1e300;
        for (int d : {1, 2, 4}) {
            const MembraneShape c = membraneResult(m, s, d);
            CHECK(c.faces.size() == m.faces.size() * size_t(d * d));
            std::string why;
            const auto g = membraneSubD(c, 0, &why);
            CHECK(g && g->FaceCount() == unsigned(c.faces.size()));
            if (!g) continue;
            ON_SubD fine(*g);
            fine.GlobalSubdivide(5);
            std::vector<ON_3dPoint> on;
            ON_SubDVertexIterator vit(fine);
            for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) on.push_back(v->SurfacePoint());
            double off = 0, anchors = 0;
            for (size_t i = 0; i < s.x.size(); ++i) {
                double d2 = 1e300;
                for (const auto& p : on) d2 = std::min(d2, (p - s.x[i]).LengthSquared());
                off = std::max(off, std::sqrt(d2));
            }
            for (int a : s.anchorPoint) {
                double d2 = 1e300;
                for (const auto& p : on) d2 = std::min(d2, (p - s.x[size_t(a)]).LengthSquared());
                anchors = std::max(anchors, std::sqrt(d2));
            }
            std::printf("  shape %d, %d a side: %d faces, %.3f off at most, anchors %.4f\n", kind, d, int(g->FaceCount()), off, anchors);
            CHECK(anchors < 1e-3);
            CHECK(off < last);
            last = off;
            if (d == 2) CHECK(off < 1.5);
        }
        CHECK(membraneResult(m, s, 32).faces.size() == s.faces.size());
    }
}

// The user, 2026-12-14: where a rim was hollowed out deeply the finished SubD's faces were turned over into slivers.
TEST(membrane_22_no_face_is_turned_over_under_a_deep_rim)
{
    ON_Mesh tube;
    for (int j = 0; j <= 4; ++j)
        for (int i = 0; i < 8; ++i) tube.SetVertex(j * 8 + i, ON_3dPoint(40 * std::cos(i * ON_PI / 4), 40 * std::sin(i * ON_PI / 4), 30 * j));
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 8; ++i) tube.SetQuad(tube.FaceCount(), j * 8 + i, j * 8 + (i + 1) % 8, (j + 1) * 8 + (i + 1) % 8, (j + 1) * 8 + i);
    for (double elasticity : {40.0, 70.0, 100.0}) {
        MembraneModel m = membraneOf(tube, 4);
        m.s.density = 8, m.s.elasticity = elasticity;
        anchorCorners(m);
        holdRings(m, false);
        for (auto& a : m.anchors) a.at.z += a.at.z > 60 ? 25 : -25;  // pulled out, as the user had them
        const MembraneShape c = membraneResult(m, relaxMembrane(m), 2);
        const SubDNet net = membraneNet(c);
        int over = 0;
        double least = 1e300;  // each corner's part of the face
        for (const auto& F : net.faces) {
            auto x = [&](size_t i) { return net.pts[size_t(F[i % 4])]; };
            const ON_3dVector all = ON_CrossProduct(x(2) - x(0), x(3) - x(1));
            for (size_t i = 0; i < 4; ++i) {
                const double part = ON_CrossProduct(x(i + 1) - x(i), x(i + 3) - x(i)) * all / all.LengthSquared();
                least = std::min(least, part), over += part < 0;
            }
        }
        std::printf("  elasticity %g: %d faces, %d corners turned over, least %.3f\n", elasticity, int(net.faces.size()), over, least);
        CHECK(over == 0);
    }
}

// The user, 2026-12-14: a membrane's face drawn out and opened, then made a membrane again: the new round opening was held
// at one point only, and the old openings in their hollows too.
TEST(membrane_23_each_opening_is_held_by_its_own_shape)
{
    // A tube whose rim is a rounded square of eight points, one corner turning a little more than the others.
    auto tube = [](double corner, double one) {
        ON_Mesh t;
        for (int j = 0; j <= 2; ++j)
            for (int i = 0; i < 8; ++i) {
                const double r = i == 1 ? one : i % 2 ? corner : 10;
                t.SetVertex(j * 8 + i, ON_3dPoint(r * std::cos(i * ON_PI / 4), r * std::sin(i * ON_PI / 4), 15 * j));
            }
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 8; ++i) t.SetQuad(t.FaceCount(), j * 8 + i, j * 8 + (i + 1) % 8, (j + 1) * 8 + (i + 1) % 8, (j + 1) * 8 + i);
        return t;
    };
    MembraneModel round = membraneOf(tube(11, 11.6), 4);
    anchorCorners(round);
    CHECK(round.anchors.empty() && round.fixedEdges.size() == 16);
    MembraneModel square = membraneOf(tube(14.142, 14.142), 4);
    anchorCorners(square);
    CHECK(square.anchors.size() == 8 && square.fixedEdges.empty());
    // Made a membrane held at the points of its rims, and that one's SubD made a membrane again: the same tips.
    MembraneModel m = membraneOf(tube(10, 10), 4);
    anchorCorners(m);
    CHECK(holdRings(m, false));
    CHECK(m.anchors.size() == 16);
    for (auto& a : m.anchors) a.at.z += a.at.z > 15 ? 15 : -15;
    const auto g = membraneSubD(membraneResult(m, relaxMembrane(m), 2), 0);
    CHECK(g);
    if (!g) return;
    MembraneModel again = membraneOf(*g, 4);
    anchorCorners(again);
    CHECK(again.anchors.size() == 16 && again.fixedEdges.empty());
    again.tips.clear(), again.anchors.clear();  // a mesh does not say which points are tips: its hollows are still left out
    anchorCorners(again);
    if (again.anchors.size() != 16) std::printf("  %d anchors\n", int(again.anchors.size()));
    CHECK(again.anchors.size() == 16);
}

// With shallow hollows between its tips such a rim looks round: holding round rims all along leaves it its tips.
TEST(membrane_24_a_shallow_scalloped_rim_keeps_its_tips)
{
    ON_Mesh t;
    for (int j = 0; j <= 2; ++j)
        for (int i = 0; i < 16; ++i) t.SetVertex(j * 16 + i, ON_3dPoint(20 * std::cos(i * ON_PI / 8), 20 * std::sin(i * ON_PI / 8), 15 * j));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 16; ++i) t.SetQuad(t.FaceCount(), j * 16 + i, j * 16 + (i + 1) % 16, (j + 1) * 16 + (i + 1) % 16, (j + 1) * 16 + i);
    MembraneModel m = membraneOf(t, 4);
    for (int v = 0; v < 48; v += v == 14 ? 18 : 2) m.tips.insert(v);  // every second point of both rims
    anchorCorners(m);
    m.tips.clear();
    CHECK(m.anchors.size() == 16 && m.fixedEdges.empty());
    CHECK(!holdRings(m, true) && m.anchors.size() == 16 && m.fixedEdges.empty());
    MembraneModel plain = membraneOf(t, 4);
    anchorCorners(plain);
    CHECK(plain.fixedEdges.size() == 32 && holdRings(plain, false) && plain.anchors.size() == 32 && holdRings(plain, true) && plain.fixedEdges.size() == 32);
}

// The grid a membrane's net was made on, found again (membraneCoarser): a net that is a coarser cage with every face
// divided in two each way. The user, 2026-12-26: after any SubD command the grid in Membrane was twice as fine.
TEST(membrane_25_the_coarser_cage_of_a_net)
{
    MembraneModel m = membraneOf(sheet(8, 4, 10), 4);
    CHECK(m.faces.size() == 32);
    MembraneModel c = m;
    CHECK(membraneCoarser(c) && c.faces.size() == 8 && c.points.size() == 15);
    // The points kept are the net's own, the faces run the way they did.
    ON_BoundingBox box;
    for (const auto& p : c.points) box.Set(p, true);
    CHECK(std::abs(box.Diagonal().x - 80) < 1e-9 && std::abs(box.Diagonal().y - 40) < 1e-9);
    auto normal = [](const MembraneModel& x, size_t f) {
        const auto& F = x.faces[f];
        return ON_CrossProduct(x.points[size_t(F[1])] - x.points[size_t(F[0])], x.points[size_t(F[3])] - x.points[size_t(F[0])]);
    };
    bool same = true;
    for (size_t f = 0; f < c.faces.size(); ++f) same = same && normal(c, f) * normal(m, 0) > 0 && std::abs(normal(c, f).Length() - 400) < 1e-6;
    CHECK(same);
    CHECK(membraneCoarser(c) && c.faces.size() == 2);
    CHECK(!membraneCoarser(c) && c.faces.size() == 2);  // 2 x 1: no coarser, and left as it is
    // A whole cell taken out: still such a net. One face of a cell: not.
    auto without = [&](std::initializer_list<int> cells) {
        MembraneModel x = m;
        std::vector<std::array<int, 4>> kept;
        for (size_t f = 0; f < x.faces.size(); ++f) {
            ON_3dPoint mid = ON_3dPoint::Origin;
            for (int v : x.faces[f]) mid += x.points[size_t(v)] / 4;
            const int cell = int(mid.x / 10) + 8 * int(mid.y / 10);
            if (std::find(cells.begin(), cells.end(), cell) == cells.end()) kept.push_back(x.faces[f]);
        }
        x.faces = kept;
        return x;
    };
    MembraneModel hole = without({2, 3, 10, 11});
    CHECK(hole.faces.size() == 28 && membraneCoarser(hole) && hole.faces.size() == 7);
    MembraneModel one = without({2});
    CHECK(!membraneCoarser(one) && one.faces.size() == 31);
    MembraneModel shifted = without({3, 4, 11, 12});  // four faces, of two cells
    CHECK(!membraneCoarser(shifted));
    // A tube 16 round and 2 high fits two cages (one turned by a face): the one that keeps the tips.
    ON_Mesh t;
    for (int j = 0; j <= 2; ++j)
        for (int i = 0; i < 16; ++i) t.SetVertex(j * 16 + i, ON_3dPoint(20 * std::cos(i * ON_PI / 8), 20 * std::sin(i * ON_PI / 8), 15 * j));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 16; ++i) t.SetQuad(t.FaceCount(), j * 16 + i, j * 16 + (i + 1) % 16, (j + 1) * 16 + (i + 1) % 16, (j + 1) * 16 + i);
    for (int odd = 0; odd < 2; ++odd) {
        MembraneModel tube = membraneOf(t, 4);
        std::vector<ON_3dPoint> tips;
        for (int i = odd; i < 16; i += 2) tube.tips.insert(i), tips.push_back(tube.points[size_t(i)]);
        CHECK(membraneCoarser(tube) && tube.faces.size() == 8 && tube.tips.size() == 8);
        bool kept = true;
        for (const ON_3dPoint& p : tips) kept = kept && std::any_of(tube.tips.begin(), tube.tips.end(), [&](int v) { return tube.points[size_t(v)].DistanceTo(p) < 1e-9; });
        CHECK(kept);
    }
    // A three-sided face: not.
    ON_Mesh tri;
    tri.SetVertex(0, ON_3dPoint(0, 0, 0)), tri.SetVertex(1, ON_3dPoint(10, 0, 0)), tri.SetVertex(2, ON_3dPoint(0, 10, 0));
    tri.SetTriangle(0, 0, 1, 2);
    MembraneModel three = membraneOf(tri, 4);
    const size_t was = three.faces.size();
    membraneCoarser(three);
    CHECK(three.faces.size() <= was);
}

// The user, 2026-12-26: "Membrane 在bridge的时候，怎么选segments? 还有确定两个边的方向一致？" The rows across a bridge
// are a number (BridgeSegments; 0: as many as fit), dashed lines show which ends will be joined before it is made, and
// FlipBridge joins them the other way round; both still change the bridge just made.
TEST(membrane_26_bridge_rows_and_which_way_round)
{
    Run r;
    const auto a = r.doc.add(sheet(4, 4, 25)), b = r.doc.add(sheet(4, 4, 25, ON_3dPoint(150, 0, 0)));
    r.doc.setSelection({a, b});
    r.run.start("Membrane", "");
    std::string said;
    r.run.onMessage([&](const std::string& line) { said += line + "\n"; });
    for (const char* w : {"Density=4", "Elasticity=0", "EdgeTightness=0", "MinNeck=0", "SnapToNodes=Yes", "Tool=Bridge", "WholeEdge=No", "BridgeSegments=0"}) r.run.typed(w);
    CHECK(r.option("BridgeSegments") == "0" && r.option("FlipBridge") == "-");
    auto guides = [&] { return r.run.preview(ON_3dPoint::UnsetPoint).guides; };
    for (const char* w : {"100,40,0", "100,60,0"}) r.run.typed(w);
    CHECK(r.option("FlipBridge") == "-" && guides().empty());  // one run so far
    for (const char* w : {"150,40,0", "150,60,0"}) r.run.typed(w);
    CHECK(r.option("FlipBridge").empty());
    // Three points a run: three dashed lines, straight across.
    auto straight = [&] {
        const auto g = guides();
        if (g.size() != 3) return -1;
        int n = 0;
        for (const auto& l : g) n += l.size() == 2 && std::abs(l[0].y - l[1].y) < 1 && std::abs(l[0].x - l[1].x) > 40;
        return n;
    };
    CHECK(straight() == 3);
    r.run.typed("FlipBridge");
    CHECK(straight() == 1);  // crossed: only the middle one is straight
    r.run.typed("FlipBridge");
    CHECK(straight() == 3);
    said.clear();
    r.run.typed("MakeBridge");
    CHECK(said.find("Bridged with 2 rows of faces") != std::string::npos);
    CHECK(r.option("BridgeSegments") == "2" && r.option("FlipBridge").empty() && guides().empty());
    // The bridge just made, with other rows, then the other way round and back: one step all along.
    r.run.typed("BridgeSegments=4");
    CHECK(r.option("BridgeSegments") == "4");
    said.clear();
    r.run.typed("FlipBridge");
    CHECK(said.find("Bridged with 4 rows") != std::string::npos);
    r.run.typed("FlipBridge");
    r.run.typed("BridgeSegments=3");
    r.run.typed("Undo");  // the bridge, whole
    CHECK(r.option("FlipBridge") == "-");
    r.run.typed("Redo");
    r.run.typed("");
    CHECK(!r.run.active() && r.made().size() == 1);
    if (r.made().empty()) return;
    auto model = [&] { return membraneOfRecord(*genRecordOf(*r.doc.find(r.made()[0])->geometry)); };
    CHECK(model().faces.size() == 32 + 2 * 3);
    CHECK(r.doc.find(r.made()[0])->geometry->IsValid());

    // The other way round, made: the second sheet is turned over to fit, and it is still one cloth with two sides.
    r.run.start("Undo", "");
    r.doc.setSelection({a, b});
    r.run.start("Membrane", "");
    for (const char* w : {"Tool=Bridge", "BridgeSegments=2", "100,40,0", "100,60,0", "150,40,0", "150,60,0", "FlipBridge", "MakeBridge", ""}) r.run.typed(w);
    CHECK(!r.run.active() && r.made().size() == 1);
    if (!r.made().empty()) {
        const MembraneModel m = model();
        CHECK(m.faces.size() == 32 + 2 * 2);
        // Every edge between two faces runs one way in one and the other way in the other.
        std::map<std::pair<int, int>, int> runs;
        for (const auto& f : m.faces)
            for (int k = 0; k < 4; ++k) ++runs[{f[size_t(k)], f[size_t((k + 1) % 4)]}];
        bool twoSides = true;
        for (const auto& [e, n] : runs) twoSides = twoSides && n == 1;
        CHECK(twoSides);
    }

    // Two edges of one cloth: one way round only. It is the one taken, whichever way the points meet best, and
    // FlipBridge says why it stays.
    Run one;
    const auto s = one.doc.add(sheet(4, 4, 25));
    one.doc.setSelection({s});
    one.run.start("Membrane", "");
    std::string heard;
    one.run.onMessage([&](const std::string& line) { heard += line + "\n"; });
    for (const char* w : {"Density=4", "Elasticity=0", "Tool=Bridge", "WholeEdge=No", "BridgeSegments=2", "0,40,0", "100,40,0", "MakeBridge"}) one.run.typed(w);
    CHECK(heard.find("Bridged with 2 rows") != std::string::npos);
    heard.clear();
    one.run.typed("FlipBridge");
    CHECK(heard.find("of one cloth") != std::string::npos);
    one.run.typed("");
    CHECK(!one.run.active() && one.made().size() == 1);
    one.doc.setSelection({});
    one.run.start("Membrane", "");
    for (const char* w : {"WholeEdge=No", "Tool=Anchor"}) one.run.typed(w);
    one.run.input(dn::Input::escape());
}

