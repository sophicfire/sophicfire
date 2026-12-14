// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72E (docs/commands/batch72_node_ecosystem.md, 72E 折纸和可展结构): crease patterns (mountain and valley chosen,
// Maekawa and Kawasaki), folding with the 72D solver (a rigid-foldable Miura-ori folds with no hinge left over), the
// four tessellations, a folded mesh unfolded again, the making (thick panels, hinges, grooves, slots, glue tabs) and the
// nodes.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Origami.h"
#include "core/nodes/PhysicsGoals.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace og = dn::nodes::origami;

namespace {

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

og::Pattern patternOf(const og::Sheet& s, bool flip = false)
{
    og::Pattern p;
    std::string why;
    std::vector<ON_Line> facets = s.facet;
    facets.insert(facets.end(), s.panel.begin(), s.panel.end());
    CHECK(og::makePattern(s.mesh, s.mountain, s.valley, facets, flip, 1e-6, p, why));
    if (!why.empty()) std::printf("  makePattern: %s\n", why.c_str());
    return p;
}

int count(const og::Pattern& p, og::Type t)
{
    int n = 0;
    for (const og::Edge& e : p.edges) n += e.type == t;
    return n;
}

// The largest change of an edge's length (or a quad diagonal's) between the flat pattern and `mesh`.
double stretchOf(const og::Pattern& p, const ON_Mesh& m)
{
    double worst = 0;
    for (const auto& F : p.faces)
        for (size_t i = 0; i < F.size(); ++i)
            for (size_t j = i + 1; j < F.size(); ++j) {
                const double flat = p.pts[size_t(F[i])].DistanceTo(p.pts[size_t(F[j])]);
                const double now = ON_3dPoint(m.m_V[F[i]]).DistanceTo(ON_3dPoint(m.m_V[F[j]]));
                worst = std::max(worst, std::fabs(flat - now));
            }
    return worst;
}

// A closed mesh's volume (its faces' signed tetrahedra from the origin).
double volumeOf(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a(m.m_V[F.vi[0]]), b(m.m_V[F.vi[1]]), c(m.m_V[F.vi[2]]), d(m.m_V[F.vi[3]]);
        v += ON_DotProduct(ON_3dVector(a), ON_CrossProduct(ON_3dVector(b), ON_3dVector(c))) / 6;
        if (F.IsQuad()) v += ON_DotProduct(ON_3dVector(a), ON_CrossProduct(ON_3dVector(c), ON_3dVector(d))) / 6;
    }
    return v;
}

}  // namespace

TEST(origami_72e_1_signs_and_one_hinge)
{
    // Two squares, one crease along x = 1: mountain at fold 0.5 of 90° is +45°, and the free panel goes down.
    ON_Mesh m;
    for (int j = 0; j <= 1; ++j)
        for (int i = 0; i <= 2; ++i) m.SetVertex(j * 3 + i, ON_3dPoint(i, j, 0));
    m.SetQuad(0, 0, 1, 4, 3);
    m.SetQuad(1, 1, 2, 5, 4);
    og::Pattern p;
    std::string why;
    CHECK(og::makePattern(m, {ON_Line(ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0))}, {}, {}, false, 1e-6, p, why));
    CHECK(count(p, og::Type::Mountain) == 1 && count(p, og::Type::Boundary) == 6);
    og::FoldSettings s;
    s.fold = 0.5, s.maxFold = ON_PI / 2, s.fixedFace = 0;
    const og::FoldResult r = og::fold(p, s);
    CHECK(r.mesh != nullptr);
    if (!r.mesh) return;
    double angle = 0;
    for (size_t e = 0; e < p.edges.size(); ++e)
        if (p.edges[e].type == og::Type::Mountain) angle = r.angles[e];
    std::printf("  one hinge: %.4f° (45), far corner z %.4f\n", angle * 180 / ON_PI, r.mesh->m_V[2].z);
    CHECK(near(angle, ON_PI / 4, 1e-4));
    // (levelled: the crease is higher than the outer edges for a mountain)
    CHECK(r.mesh->m_V[1].z > r.mesh->m_V[2].z + 0.3 && r.mesh->m_V[1].z > r.mesh->m_V[0].z + 0.3);
    // Flip turns it over: a valley, the panel goes up.
    CHECK(og::makePattern(m, {ON_Line(ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0))}, {}, {}, true, 1e-6, p, why));
    CHECK(count(p, og::Type::Valley) == 1);
    const og::FoldResult up = og::fold(p, s);
    CHECK(up.mesh && up.mesh->m_V[1].z < up.mesh->m_V[2].z - 0.3);
}

TEST(origami_72e_2_miura_rigid)
{
    const og::Sheet sheet = og::miura(6, 6, 10, 10, 70 * ON_PI / 180);
    og::Pattern p = patternOf(sheet);
    CHECK(count(p, og::Type::Auto) == 0);
    // Every inner vertex: four creases, Maekawa ±2, Kawasaki, folds rigidly.
    int flat = 0, rigid = 0;
    for (const og::VertexCheck& c : p.checks) flat += c.flatFoldable, rigid += c.rigid;
    std::printf("  miura: %zu inner vertices, %d flat-foldable, %d rigid\n", p.checks.size(), flat, rigid);
    CHECK(p.checks.size() == 25 && flat == 25 && rigid == 25);
    // Folding: placing the panels about their creases already closes (no stretch), so the solver has nothing to do.
    for (double f : {0.2, 0.5, 0.8}) {
        const auto targets = og::foldTargets(p, f, ON_PI);
        const auto placed = og::placePanels(p, targets, -1);
        ON_Mesh pm = sheet.mesh;
        for (size_t v = 0; v < placed.size(); ++v) pm.m_V[int(v)] = ON_3fPoint(placed[v]);
        // (topology vertices are the sheet's vertices: the sheet has no repeats)
        double worst = 0;
        for (size_t e = 0; e < p.edges.size(); ++e)
            if (p.edges[e].type == og::Type::Mountain || p.edges[e].type == og::Type::Valley)
                worst = std::max(worst, std::fabs(og::foldAngle(p, placed, int(e)) - targets[e]));
        og::FoldSettings s;
        s.fold = f;
        testing::Stopwatch w;
        const og::FoldResult r = og::fold(p, s);
        CHECK(r.mesh != nullptr);
        if (!r.mesh) continue;
        const ON_BoundingBox b = r.mesh->BoundingBox();
        std::printf("  miura fold %.1f: placed hinge off %.1e, solved hinge off %.1e, stretch %.1e, %lld iterations (%s), box %.2f × %.2f × %.2f, %.3f s\n", f,
                    worst, r.worstHinge, stretchOf(p, *r.mesh), r.iterations, r.stoppedBy.c_str(), b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y,
                    b.m_max.z - b.m_min.z, w.wall());
        CHECK(worst < 1e-6);
        CHECK(r.worstHinge < 1e-5 && stretchOf(p, *r.mesh) < 1e-4);
        CHECK(w.within(2));
    }
    // Folding further makes it smaller one way: the box along the rows shrinks with the fold.
    double last = ON_DBL_MAX;
    for (double f : {0.0, 0.3, 0.6, 0.9}) {
        og::FoldSettings s;
        s.fold = f;
        const og::FoldResult r = og::fold(p, s);
        const double span = r.mesh ? r.mesh->BoundingBox().m_max.x - r.mesh->BoundingBox().m_min.x : 0;
        CHECK(span < last + 1e-9);
        last = span;
    }
}

TEST(origami_72e_3_choosing_mountain_valley)
{
    // The Miura with only its zigzag columns given: its rows are chosen, the same as the pattern's own.
    const og::Sheet sheet = og::miura(5, 5, 10, 8, 65 * ON_PI / 180);
    std::vector<ON_Line> zm, zv;
    for (const ON_Line& l : sheet.mountain)
        if (std::fabs(l.from.y - l.to.y) > 1e-9) zm.push_back(l);
    for (const ON_Line& l : sheet.valley)
        if (std::fabs(l.from.y - l.to.y) > 1e-9) zv.push_back(l);
    og::Pattern p;
    std::string why;
    CHECK(og::makePattern(sheet.mesh, zm, zv, {}, false, 1e-6, p, why));
    og::Pattern full = patternOf(sheet);
    int same = 0, creases = 0;
    for (size_t e = 0; e < p.edges.size(); ++e) {
        if (p.edges[e].type != og::Type::Mountain && p.edges[e].type != og::Type::Valley) continue;
        ++creases;
        same += p.edges[e].type == full.edges[e].type;
    }
    std::printf("  miura rows chosen: %d of %d creases as the pattern has them\n", same, creases);
    CHECK(creases == 40 && same == creases);
    // Nothing given at all: a choice that keeps Maekawa everywhere (and the odd one out).
    CHECK(og::makePattern(sheet.mesh, {}, {}, {}, false, 1e-6, p, why));
    int ok = 0;
    for (const og::VertexCheck& c : p.checks) ok += std::abs(c.maekawa) == 2;
    std::printf("  miura chosen from nothing: Maekawa at %d of %zu, %zu warnings\n", ok, p.checks.size(), p.warnings.size());
    CHECK(ok == int(p.checks.size()));
}

TEST(origami_72e_4_tessellations)
{
    struct Case {
        const char* name;
        og::Sheet sheet;
        double fold;
    };
    for (const Case& c : {Case{"yoshimura", og::yoshimura(8, 4, 10, 8), 0.5}, Case{"waterbomb", og::waterbomb(6, 6, 10, 5), 0.5},
                          Case{"diagonal grid", og::diagonalGrid(6, 100), 0.6}}) {
        og::Pattern p = patternOf(c.sheet);
        int maekawa = 0, even = 0;
        for (const og::VertexCheck& v : p.checks)
            if (v.degree % 2 == 0) ++even, maekawa += std::abs(v.maekawa) == 2;
        og::FoldSettings s;
        s.fold = c.fold;
        testing::Stopwatch w;
        const og::FoldResult r = og::fold(p, s);
        CHECK(r.mesh != nullptr);
        if (!r.mesh) continue;
        const ON_BoundingBox b = r.mesh->BoundingBox();
        std::printf("  %s: %d faces, %d mountain, %d valley, Maekawa at %d of %d; fold %.1f: hinge off %.3f rad, stretch %.2e, %lld iterations (%s), box %.1f × %.1f × %.1f, %.2f s\n",
                    c.name, c.sheet.mesh.m_F.Count(), count(p, og::Type::Mountain), count(p, og::Type::Valley), maekawa, even, c.fold, r.worstHinge,
                    stretchOf(p, *r.mesh), r.iterations, r.stoppedBy.c_str(), b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y, b.m_max.z - b.m_min.z, w.wall());
        CHECK(maekawa == even && count(p, og::Type::Auto) == 0);
        CHECK(b.m_max.z - b.m_min.z > 1);  // it folded out of the plane
        CHECK(stretchOf(p, *r.mesh) < 0.05 * p.size);
        CHECK(w.within(10));
    }
}

TEST(origami_72e_5_wrap_and_unfold)
{
    // Yoshimura rolled into a tube: the left and right edges join; the result goes round the axis (both ways across it
    // at least half the flat circumference / π) and the panels keep their size.
    const og::Sheet sheet = og::yoshimura(12, 4, 10, 8);
    og::Pattern p = patternOf(sheet);
    og::FoldSettings s;
    s.fold = 0.5, s.wrap = true, s.iterations = 6000, s.seconds = 60;
    testing::Stopwatch w;
    const og::FoldResult r = og::fold(p, s);
    CHECK(r.mesh != nullptr);
    if (r.mesh) {
        const ON_BoundingBox b = r.mesh->BoundingBox();
        double lengths = 1e9;
        for (const auto& x : r.residuals)
            if (x.kind == "Length") lengths = x.max;
        std::printf("  yoshimura tube: %d vertices (flat %zu), box %.1f × %.1f × %.1f, lengths off %.3f, %lld iterations (%s), %.2f s\n", r.mesh->m_V.Count(),
                    p.pts.size(), b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y, b.m_max.z - b.m_min.z, lengths, r.iterations, r.stoppedBy.c_str(),
                    w.wall());
        CHECK(r.mesh->m_V.Count() == int(p.pts.size()) - 5);  // the right edge's five points joined to the left's
        CHECK(b.m_max.x - b.m_min.x > 120 / ON_PI / 2 && b.m_max.z - b.m_min.z > 120 / ON_PI / 2);
        CHECK(lengths < 0.1);  // of edges 8 to 10 long
    }
    // A folded Miura read back: its folds give mountain and valley, unfolding gives the flat pattern again.
    const og::Sheet miura = og::miura(4, 4, 10, 10, 70 * ON_PI / 180);
    og::Pattern mp = patternOf(miura);
    og::FoldSettings ms;
    ms.fold = 0.6;
    const og::FoldResult mr = og::fold(mp, ms);
    CHECK(mr.mesh != nullptr);
    if (!mr.mesh) return;
    og::Pattern back;
    std::string why;
    CHECK(og::makePattern(*mr.mesh, {}, {}, {}, false, 1e-6, back, why));
    CHECK(back.fromFolded);
    int same = 0, creases = 0;
    for (size_t e = 0; e < mp.edges.size(); ++e)
        if (mp.edges[e].type == og::Type::Mountain || mp.edges[e].type == og::Type::Valley) {
            ++creases;
            // The same edges (the mesh's vertices are in the pattern's order).
            for (const og::Edge& b : back.edges)
                if (std::minmax(b.a, b.b) == std::minmax(mp.edges[e].a, mp.edges[e].b)) same += b.type == mp.edges[e].type;
        }
    double worst = 0;
    for (const og::Edge& e : back.edges)
        worst = std::max(worst, std::fabs(back.pts[size_t(e.a)].DistanceTo(back.pts[size_t(e.b)]) - mp.pts[size_t(e.a)].DistanceTo(mp.pts[size_t(e.b)])));
    std::printf("  folded miura read back: %d of %d creases the same, unfolded lengths off %.1e, %zu warnings\n", same, creases, worst, back.warnings.size());
    CHECK(same == creases && worst < 1e-5);
    // And it folds again towards its own folds: at fold 1 the same shape.
    og::FoldSettings again;
    again.fold = 1;
    const og::FoldResult rr = og::fold(back, again);
    CHECK(rr.mesh && rr.worstHinge < 1e-4);
}

TEST(origami_72e_6_making)
{
    const og::Sheet sheet = og::miura(3, 3, 10, 10, 70 * ON_PI / 180);
    og::Pattern p = patternOf(sheet);
    og::FoldSettings s;
    s.fold = 0.5;
    const og::FoldResult r = og::fold(p, s);
    CHECK(r.mesh != nullptr);
    if (!r.mesh) return;
    std::vector<ON_Line> creases = r.mountain;
    creases.insert(creases.end(), r.valley.begin(), r.valley.end());
    CHECK(creases.size() == 12);
    // Thick panels: one closed slab per panel, set back from the creases only.
    const auto panels = og::thickPanels(*r.mesh, creases, 1, 0.6, 0, 1e-6);
    CHECK(panels.size() == 9);
    double vol = 0;
    bool closed = true;
    for (const auto& m : panels) {
        closed = closed && m->IsClosed();
        vol += volumeOf(*m);
    }
    // A corner panel (two crease sides) loses about 0.3 × 10 on each; the middle one four sides.
    const double area = 9 * 10 * 10 * std::sin(70 * ON_PI / 180);
    std::printf("  thick panels: %zu, closed %d, volume %.1f (flat sheet %.1f)\n", panels.size(), int(closed), vol, area);
    CHECK(closed && vol < area && vol > 0.8 * area);
    // Knuckles: three per crease; grooves: one V per crease, valley ones from the top; slots; a glue tab.
    CHECK(og::knuckles(creases, 1, 3, 0.5).size() == 36);
    std::vector<ON_Line> flatCreases = sheet.mountain;
    std::vector<int> sign(flatCreases.size(), 1);
    for (const ON_Line& l : sheet.valley) flatCreases.push_back(l), sign.push_back(-1);
    const auto g = og::grooves(flatCreases, sign, ON_3dVector::ZAxis, 2, 1, ON_PI / 2);
    CHECK(g.size() == flatCreases.size());
    bool ok = true;
    for (size_t i = 0; i < g.size(); ++i) {
        const ON_BoundingBox b = g[i]->BoundingBox();
        ok = ok && g[i]->IsClosed() && volumeOf(*g[i]) > 0;
        // A valley's V reaches 1 down from the top (z 0); a mountain's 1 up from the bottom (z -2).
        ok = ok && (sign[i] < 0 ? near(b.m_min.z, -1, 1e-9) : near(b.m_max.z, -1, 1e-9));
    }
    CHECK(ok);
    const auto sl = og::slots({ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0))}, ON_3dVector::ZAxis, 0.4, 4, 0.5);
    CHECK(sl.size() == 4 && sl[0].IsClosed(0) && near(sl[0][1].x - sl[0][0].x, (10 - 2.5) / 4, 1e-9));
    const ON_Polyline tab = og::glueTab(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), -ON_3dVector::YAxis, 2, ON_PI / 4);
    CHECK(tab.Count() == 5 && near(tab[1].y, -2, 1e-9) && near(tab[1].x, 2, 1e-9));
}

TEST(origami_72e_7_nodes)
{
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    // Miura-ori -> Crease Mesh (checks) and Fold -> Thick Panels, Crease Hinges; Unfold Drawing -> Lay Out Flat; Fold's
    // goals -> Solver.
    const NodeId miura = g.add("fold.miura"), crease = g.add("fold.crease"), fold = g.add("fold.fold"), thick = g.add("fold.thick");
    const NodeId hinge = g.add("fold.hinge"), unfold = g.add("fold.unfold"), layout = g.add("flat.layout"), solver = g.add("phys.solver");
    CHECK(miura && crease && fold && thick && hinge && unfold && layout && solver);
    g.setValue(miura, "Columns", {Value::integer(4)});
    g.setValue(miura, "Rows", {Value::integer(4)});
    for (NodeId to : {crease, fold, unfold})
        for (const char* p : {"Mesh", "Mountain", "Valley", "Facets"}) CHECK(g.connect(miura, p, to, p));
    g.setValue(fold, "Fold", {Value::number(0.6)});
    CHECK(g.connect(fold, "Folded", thick, "Mesh"));
    CHECK(g.connect(fold, "Mountain", thick, "Mountain"));
    CHECK(g.connect(fold, "Valley", thick, "Valley"));
    CHECK(g.connect(fold, "Folded", hinge, "Mesh"));
    CHECK(g.connect(fold, "Mountain", hinge, "Mountain"));
    CHECK(g.connect(fold, "Valley", hinge, "Valley"));
    g.setValue(unfold, "Tabs", {Value::text("Right")});
    CHECK(g.connect(unfold, "Panels", layout, "Pieces"));
    CHECK(g.connect(fold, "Goals", solver, "Goals"));
    ev.runAll(ctx);
    for (NodeId id : {miura, crease, fold, thick, hinge, unfold, layout, solver}) {
        const NodeState* st = g.state(id);
        CHECK(st && st->error.empty());
        if (st && !st->error.empty()) std::printf("  node error: %s\n", st->error.c_str());
    }
    const NodeState* ms = g.state(miura);
    CHECK(ms->outputs[1].size() + ms->outputs[2].size() == 24);  // 3 zigzag columns × 4 + 3 rows × 4
    const NodeState* cs = g.state(crease);
    CHECK(cs->outputs[6].size() == 9 && *cs->outputs[8][0].asBoolean() && *cs->outputs[9][0].asBoolean() && cs->outputs[4].size() == 24);
    const NodeState* fs = g.state(fold);
    const double worst = fs->outputs[7].empty() ? 1e9 : *fs->outputs[7][0].asNumber();
    std::printf("  fold node: worst hinge %.2e°, %s, %zu goals\n", worst, fs->outputs[6].empty() ? "" : fs->outputs[6][0].asText()->c_str(), fs->outputs[4].size());
    CHECK(worst < 1e-3 && fs->outputs[3].size() == 24 && fs->outputs[4].size() > 24);
    // Fold 0.6 of 180° for the largest crease: Fold Angles give it.
    double most = 0;
    for (const Value& v : fs->outputs[3]) most = std::max(most, std::fabs(*v.asNumber()));
    // (180° is held 0.02 rad short of flat-folded, where the panels would lie on each other.)
    const double asked = 0.6 * (ON_PI - 0.02) * 180 / ON_PI;
    std::printf("  largest fold angle %.4f° (%.4f)\n", most, asked);
    CHECK(near(most, asked, 1e-3));
    CHECK(g.state(thick)->outputs[0].size() == 16 && g.state(hinge)->outputs[0].size() == 72);
    const NodeState* us = g.state(unfold);
    CHECK(us->outputs[0].size() == 1 && us->outputs[4].size() == 4 && us->outputs[5].size() == 16);
    CHECK(g.state(layout)->outputs[0].size() == 16);
    const NodeState* ss = g.state(solver);
    CHECK(ss && !ss->outputs[0].empty());
    // Grooves need the flat sheet; Knuckles take any.
    g.setValue(hinge, "Style", {Value::text("Grooves")});
    ev.runAll(ctx);
    CHECK(!g.state(hinge)->error.empty());
    CHECK(g.connect(miura, "Mesh", hinge, "Mesh"));
    CHECK(g.connect(miura, "Mountain", hinge, "Mountain"));
    CHECK(g.connect(miura, "Valley", hinge, "Valley"));
    ev.runAll(ctx);
    CHECK(g.state(hinge)->error.empty() && g.state(hinge)->outputs[0].size() == 24);
    // Every pattern node, and the errors.
    for (const char* k : {"fold.yoshimura", "fold.waterbomb", "fold.diagrid"}) {
        const NodeId id = g.add(k);
        ev.runAll(ctx);
        CHECK(g.state(id) && g.state(id)->error.empty() && g.state(id)->outputs[0].size() == 1 && !g.state(id)->outputs[1].empty());
    }
    const NodeId bad = g.add("fold.miura");
    g.setValue(bad, "Angle", {Value::number(90)});
    ev.runAll(ctx);
    CHECK(!g.state(bad)->error.empty());
    const NodeId nothing = g.add("fold.fold");
    ev.runAll(ctx);
    // Nothing wired: the node waits for its Mesh (no output, no error).
    const NodeState* ns = g.state(nothing);
    CHECK(ns && (ns->outputs.empty() || ns->outputs[0].empty()));
}

namespace dn::nodes::kindlib {
const std::vector<std::string>& origamiWords();
}

TEST(origami_72e_8_words)
{
    const auto& w = kindlib::origamiWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int n = 0;
    for (const NodeKind& k : nodeKinds()) {
        if (k.key.rfind("fold.", 0) != 0) continue;
        ++n;
        bool ok = has(k.name) && has(k.category) && k.category == "Origami" && !kindDescription(k.key).empty();
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        for (const Port& p : k.inputs)
            if (p.choices)
                for (const auto& [v, label] : p.choices()) ok = ok && has(label);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
    }
    CHECK(n == 9);
    CHECK(std::find(basicCategories().begin(), basicCategories().end(), "Origami") != basicCategories().end());
}
