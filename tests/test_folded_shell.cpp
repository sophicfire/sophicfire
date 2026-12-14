// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FoldedShell (docs/commands/folded_shell.md, section 5).
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/FoldedShell.h"
#include "core/History.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    dn::ObjectId line(const ON_3dPoint& a, const ON_3dPoint& b) { return doc.add(ON_LineCurve(a, b)); }
    // FoldedShell on the curves with the options typed (defaults otherwise, a fixed number of steps), Enter.
    void shell(std::initializer_list<dn::ObjectId> curves, std::initializer_list<const char*> options)
    {
        doc.setSelection(std::vector<dn::ObjectId>(curves));
        run.typed("FoldedShell");
        for (const char* o : {"Width=40", "Folds=8", "Segments=16", "Force=300", "RidgeStiffness=2", "ValleyStiffness=5",
                              "Supports=Ends", "Iterations=200", "Output=SubD"})
            run.typed(o);
        for (const char* o : options) run.typed(o);
        run.input(dn::Input::enter());
    }
    std::vector<const dn::Object*> made(size_t from) const
    {
        std::vector<const dn::Object*> out;
        for (size_t i = from; i < doc.objects().size(); ++i) out.push_back(&doc.objects()[i]);
        return out;
    }
};

dn::FoldedShellOptions defaults()
{
    dn::FoldedShellOptions o;
    o.live = false;
    return o;
}

// A model of the pieces run for `steps` steps.
dn::FoldedShellSim simOf(const std::vector<std::pair<ON_2dPoint, ON_2dPoint>>& pieces, const dn::FoldedShellOptions& o,
                         int steps)
{
    dn::FoldedShellSim s = dn::buildFoldedShell(dn::foldedShellGraph(pieces, 1e-6), o, {});
    s.step(steps);
    return s;
}

// Mean height of the lines of a kind (over the strip's lines of that kind).
double meanHeight(const dn::FoldedShellSim& s, int kind)
{
    double sum = 0;
    int n = 0;
    for (const auto& st : s.strips)
        for (size_t r = 0; r < st.grid.size(); ++r)
            if (st.kind[r] == kind)
                for (int i : st.grid[r]) sum += s.pos[size_t(i)].z, ++n;
    return n ? sum / n : 0;
}

int creaseEdges(const ON_SubD& s, int* open = nullptr)
{
    int creases = 0, opened = 0;
    ON_SubDEdgeIterator it(s);
    for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) {
        if (e->FaceCount() == 1) ++opened;
        else if (e->FaceCount() == 2 && e->IsCrease()) ++creases;
    }
    if (open) *open = opened;
    return creases;
}

}  // namespace

// 1. One straight line, Folds=8: one strip of 8 panels, both ends pinned on the ground, the middle risen; ridges higher.
TEST(folded_shell_1_one_line)
{
    const auto s = simOf({{ON_2dPoint(0, 0), ON_2dPoint(300, 0)}}, defaults(), 600);
    CHECK(s.strips.size() == 1);
    CHECK(s.strips[0].grid.size() == 9);  // two long edges and seven folds: eight panels
    CHECK(s.strips[0].grid[0].size() == 17);
    int pinned = 0;
    for (size_t i = 0; i < s.pos.size(); ++i)
        if (s.fixed[i]) {
            ++pinned;
            CHECK(s.pos[i].z == 0);
            CHECK(std::abs(s.pos[i].x) < 1e-9 || std::abs(s.pos[i].x - 300) < 1e-9);
        }
    CHECK(pinned == 18);  // both ends across the strip
    double top = 0;
    for (const auto& st : s.strips)
        for (const auto& row : st.grid) top = std::max(top, s.pos[size_t(row[8])].z);
    CHECK(top > 20);
    for (const auto& p : s.pos) CHECK(p.z >= 0);
    CHECK(meanHeight(s, dn::FoldedShellSim::Ridge) > meanHeight(s, dn::FoldedShellSim::Valley) + 1);

    // Through the command: one SubD of 8 x 16 faces.
    Session t;
    const auto c = t.line(P(0, 0), P(300, 0));
    const size_t before = t.doc.objects().size();
    t.shell({c}, {});
    const auto made = t.made(before);
    CHECK(made.size() == 1);
    const auto* sd = made.empty() ? nullptr : ON_SubD::Cast(made[0]->geometry.get());
    CHECK(sd && sd->FaceCount() == 128);
    CHECK(t.said.find("112 crease edges") != std::string::npos);
}

// 2. Two lines crossing: four strips mitred in the middle and welded there, no gaps.
TEST(folded_shell_2_cross_welded)
{
    const auto g = dn::foldedShellGraph({{ON_2dPoint(-150, 0), ON_2dPoint(150, 0)}, {ON_2dPoint(0, -150), ON_2dPoint(0, 150)}}, 1e-6);
    CHECK(g.nodes.size() == 5);
    CHECK(g.edges.size() == 4);
    auto o = defaults();
    dn::FoldedShellSim s = dn::buildFoldedShell(g, o, {});
    // The strips meet at one shared point in the middle (every strip's middle fold ends there).
    int atCentre = 0, centre = -1;
    for (size_t i = 0; i < s.pos.size(); ++i)
        if (std::hypot(s.pos[i].x, s.pos[i].y) < 1e-6) ++atCentre, centre = int(i);
    CHECK(atCentre == 1);
    s.step(300);
    CHECK(s.strips.size() == 4);
    auto sd = dn::foldedShellSubD(s, ON_Xform::IdentityTransformation);
    CHECK(sd != nullptr);
    if (!sd) return;
    // Open edges only round the outside: each strip's two long edges (16 segments each) and its free end (8).
    int open = 0;
    creaseEdges(*sd, &open);
    CHECK(open == 4 * (2 * 16 + 8));
    // One piece: every face reached from the first through shared edges.
    const dn::SubDNet net = dn::subdNet(*sd);
    std::vector<int> seen(net.faces.size(), 0), stack = {0};
    seen[0] = 1;
    while (!stack.empty()) {
        const int f = stack.back();
        stack.pop_back();
        const auto& loop = net.faces[size_t(f)];
        for (size_t k = 0; k < loop.size(); ++k)
            for (const auto& [g2, at] : net.facesOf(loop[k], loop[(k + 1) % loop.size()]))
                if (!seen[size_t(g2)]) seen[size_t(g2)] = 1, stack.push_back(g2);
    }
    CHECK(std::count(seen.begin(), seen.end(), 1) == int(net.faces.size()));
    // The middle has risen above the ends.
    CHECK(centre >= 0 && s.pos[size_t(centre)].z > 10);
}

// 3. Output=Lines: ridge, valley and edge lines, each on its own sublayer.
TEST(folded_shell_3_lines_on_sublayers)
{
    Session t;
    const auto c = t.line(P(0, 0), P(300, 0));
    const size_t before = t.doc.objects().size();
    t.shell({c}, {"Output=Lines"});
    const auto made = t.made(before);
    CHECK(made.size() == 4 + 3 + 4);  // folds 1,3,5,7 ridges; 2,4,6 valleys; two long edges and two ends
    const auto& layers = t.doc.layers();
    auto layerNamed = [&](const char* name) {
        for (size_t i = 0; i < layers.size(); ++i)
            if (layers[i].name == name) return int(i);
        return -1;
    };
    const int parent = layerNamed("Folded Shell"), ridge = layerNamed("Ridge"), valley = layerNamed("Valley"),
              edges = layerNamed("Edges");
    CHECK(parent >= 0 && ridge >= 0 && valley >= 0 && edges >= 0);
    if (parent < 0 || ridge < 0 || valley < 0 || edges < 0) return;
    CHECK(layers[size_t(ridge)].parent == parent && layers[size_t(valley)].parent == parent &&
          layers[size_t(edges)].parent == parent);
    int r = 0, v = 0, e = 0;
    for (const auto* o : made) {
        CHECK(ON_Curve::Cast(o->geometry.get()) != nullptr);
        r += o->layer == ridge;
        v += o->layer == valley;
        e += o->layer == edges;
    }
    CHECK(r == 4 && v == 3 && e == 4);
}

// 4. Output=SubD: as many crease edges as fold line segments; ToNURBS turns it into surfaces.
TEST(folded_shell_4_subd_creases)
{
    const auto s = simOf({{ON_2dPoint(0, 0), ON_2dPoint(300, 0)}, {ON_2dPoint(300, 0), ON_2dPoint(300, 200)}}, defaults(), 300);
    const int folds = dn::foldedShellFoldSegments(s);
    CHECK(folds == 2 * 7 * 16);
    auto sd = dn::foldedShellSubD(s, ON_Xform::IdentityTransformation);
    CHECK(sd != nullptr);
    if (!sd) return;
    CHECK(creaseEdges(*sd) == folds);
    auto b = dn::subdToBrep(*sd, 0.01);
    CHECK(b != nullptr && b->m_F.Count() > 0);

    // Mesh and Surfaces too.
    auto m = dn::foldedShellMesh(s, ON_Xform::IdentityTransformation);
    CHECK(m && m->QuadCount() == 2 * 8 * 16);
    const auto srfs = dn::foldedShellSurfaces(s, ON_Xform::IdentityTransformation);
    CHECK(srfs.size() == 16);
    for (const auto& f : srfs) CHECK(f->IsValid());
    // Surfaces face up (the shell's top), as the SubD's faces do.
    const ON_3dVector n = srfs[3]->NormalAt(0.5, 0.5);
    CHECK(n.z > 0);
}

// 5. RidgeStiffness = ValleyStiffness: ridges and valleys equally high (no corrugation).
TEST(folded_shell_5_equal_stiffness_flat)
{
    auto o = defaults();
    o.ridge = o.valley = 5;
    const auto s = simOf({{ON_2dPoint(0, 0), ON_2dPoint(300, 0)}}, o, 400);
    double worst = 0;
    for (size_t j = 0; j < s.strips[0].grid[0].size(); ++j) {
        const double z0 = s.pos[size_t(s.strips[0].grid[0][j])].z;
        for (const auto& row : s.strips[0].grid) worst = std::max(worst, std::abs(s.pos[size_t(row[j])].z - z0));
    }
    CHECK(worst < 1e-9);
    CHECK(std::abs(meanHeight(s, dn::FoldedShellSim::Ridge) - meanHeight(s, dn::FoldedShellSim::Valley)) < 1e-9);
}

// 6. Iterations=200 twice: the same result (deterministic).
TEST(folded_shell_6_deterministic)
{
    Session t;
    const auto a = t.line(P(-150, 0), P(150, 0));
    const auto b = t.line(P(0, -150), P(0, 150));
    size_t before = t.doc.objects().size();
    t.shell({a, b}, {"Output=Mesh"});
    const auto first = t.made(before);
    before = t.doc.objects().size();
    t.shell({a, b}, {"Output=Mesh"});
    const auto second = t.made(before);
    CHECK(first.size() == 1 && second.size() == 1);
    if (first.size() != 1 || second.size() != 1) return;
    const auto* m1 = ON_Mesh::Cast(first[0]->geometry.get());
    const auto* m2 = ON_Mesh::Cast(second[0]->geometry.get());
    CHECK(m1 && m2 && m1->VertexCount() == m2->VertexCount());
    if (!m1 || !m2) return;
    bool same = true;
    for (int i = 0; i < m1->VertexCount(); ++i) same = same && m1->Vertex(i) == m2->Vertex(i);
    CHECK(same);
    CHECK(m1->BoundingBox().m_max.z > 10);
}

// 7. History on, the centerline changed: the shell is made again.
TEST(folded_shell_7_history_follows)
{
    Session t;
    ON_NurbsCurve nc;
    ON_LineCurve(P(0, 0), P(300, 0)).GetNurbForm(nc);
    const auto c = t.doc.add(nc);
    dn::historySettings() = dn::HistorySettings{};
    dn::historySettings().record = true;
    const size_t before = t.doc.objects().size();
    t.shell({c}, {});
    const auto made = t.made(before);
    CHECK(made.size() == 1);
    if (made.size() != 1) return;
    const dn::ObjectId shell = made[0]->id;
    CHECK(dn::hasHistory(*t.doc.find(shell)));
    const double x0 = t.doc.find(shell)->geometry->BoundingBox().m_max.x;
    // The line's end dragged 100 further.
    t.doc.beginUndo("Drag control points");
    auto g = dn::withPointsTransformed(*t.doc.find(c)->geometry, {1}, ON_Xform::TranslationTransformation(ON_3dVector(100, 0, 0)));
    CHECK(g != nullptr);
    if (g) t.doc.replace(c, *g);
    t.doc.endUndo();
    const ON_BoundingBox box = t.doc.find(shell)->geometry->BoundingBox();
    CHECK(box.m_max.x > x0 + 90);
    CHECK(box.m_max.z > 10);
    CHECK(dn::hasHistory(*t.doc.find(shell)));
    // Moved up whole, the shell goes with it (worked out on the plane the curve lies in).
    t.doc.beginUndo("Move");
    std::unique_ptr<ON_Geometry> moved(ON_Geometry::Cast(t.doc.find(c)->geometry->Duplicate()));
    const ON_Xform up = ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 50));
    moved->Transform(up);
    t.doc.replace(c, *moved, &up);
    t.doc.endUndo();
    CHECK(std::abs(t.doc.find(shell)->geometry->BoundingBox().m_min.z - 50) < 1e-6);
    dn::historySettings() = dn::HistorySettings{};
}

// Live: the preview keeps rising while the window polls; Enter makes what is there. Supports=Pick pins at the points.
TEST(folded_shell_live_and_pick)
{
    Session t;
    const auto c = t.line(P(0, 0), P(300, 0));
    t.doc.setSelection({c});
    t.run.typed("FoldedShell");
    t.run.typed("Iterations=Live");
    t.run.typed("Supports=Pick");
    t.run.input(dn::Input::picked(P(150, 0)));  // the middle pinned: the ends rise
    for (int i = 0; i < 20; ++i) t.run.poll();
    const size_t before = t.doc.objects().size();
    t.run.input(dn::Input::enter());
    const auto made = t.made(before);
    CHECK(made.size() == 1);
    if (made.empty()) return;
    const ON_BoundingBox box = made[0]->geometry->BoundingBox();
    CHECK(box.m_max.z > 5);
    // Without supports at all, nothing is made and it says why.
    Session u;
    const auto a = u.line(P(0, 0), P(100, 0));
    const auto b = u.line(P(100, 0), P(100, 100));
    const auto d = u.line(P(100, 100), P(0, 100));
    const auto e = u.line(P(0, 100), P(0, 0));
    u.doc.setSelection({a, b, d, e});
    u.run.typed("FoldedShell");
    u.run.typed("Supports=Ends");
    CHECK(u.said.find("no free ends") != std::string::npos);
    u.run.input(dn::Input::escape());
}

// 修正 2026-11-17 (the panel): Pause stops Live and Space types it; the panel's flag; "Name=Value" while a value is asked.
TEST(folded_shell_pause_and_panel_flag)
{
    Session s;
    const dn::ObjectId a = s.line(P(-150, 0), P(150, 0));
    s.doc.setSelection({a});
    s.run.typed("FoldedShell");
    // Every option typed: the command remembers them from earlier runs (other tests).
    for (const char* o : {"Width=40", "Folds=8", "Segments=16", "Force=300", "RidgeStiffness=2", "ValleyStiffness=5",
                          "Supports=Ends", "Iterations=Live", "Output=SubD"})
        s.run.typed(o);
    CHECK(s.run.prompt().foldedShell);
    CHECK(s.run.prompt().spaceTyped == "Pause");
    auto value = [&](const char* n) {
        for (const auto& o : s.run.prompt().options)
            if (o.name == n) return o.value;
        return std::string("-");
    };
    CHECK(value("Pause") == "No");
    // Paused before the first step (one poll can settle a single line on a fast machine).
    s.run.typed(s.run.prompt().spaceTyped);
    CHECK(value("Pause") == "Yes");
    const std::string at = s.run.preview(ON_3dPoint::UnsetPoint).readout;
    CHECK(at.find("(paused)") != std::string::npos);
    CHECK(!s.run.poll());
    CHECK(s.run.preview(ON_3dPoint::UnsetPoint).readout == at);
    s.run.typed("Pause");
    CHECK(value("Pause") == "No" && s.run.poll());
    s.run.typed("Pause=Yes");
    CHECK(value("Pause") == "Yes");
    // A changed option starts again from flat, running.
    s.run.typed("Width=50");
    CHECK(value("Pause") == "No" && value("Width") == "50");
    // Asked for one value, "Name=Value" sets that option instead.
    s.run.typed("Folds");
    CHECK(s.run.prompt().foldedShell && value("Width") == "-");
    s.run.typed("Force=500");
    CHECK(value("Force") == "500" && value("Folds") == "8");
    // A fixed number of steps: no Pause.
    s.run.typed("Iterations=50");
    CHECK(value("Pause") == "-" && s.run.prompt().spaceTyped.empty());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
}
