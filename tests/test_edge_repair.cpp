// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Edge repair: RebuildEdges, ExtractBadSrf, SplitEdge, MergeEdge, MergeAllEdges, JoinEdge
// (docs/commands/edge_repair.md, section 5).
#include <cmath>
#include <memory>

#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/EdgeRepair.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box(double x0 = 0)
{
    ON_3dPoint c[8] = {P(x0, 0, 0), P(x0 + 10, 0, 0), P(x0 + 10, 10, 0), P(x0, 10, 0),
                       P(x0, 0, 10), P(x0 + 10, 0, 10), P(x0 + 10, 10, 10), P(x0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// A box with one edge's curve moved 1 off its faces (openNURBS finds it not valid).
ON_Brep broken(double x0 = 0)
{
    ON_Brep b(*box(x0));
    b.m_C3[b.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 1));
    return b;
}
// Loose edges (tolerance 1) with one edge's curve 0.5 off: openNURBS lets it pass.
ON_Brep loose(double x0 = 0)
{
    ON_Brep b(*box(x0));
    for (int e = 0; e < b.m_E.Count(); ++e) b.m_E[e].m_tolerance = 1;
    for (int t = 0; t < b.m_T.Count(); ++t) b.m_T[t].m_tolerance[0] = b.m_T[t].m_tolerance[1] = 1;
    for (int v = 0; v < b.m_V.Count(); ++v) b.m_V[v].m_tolerance = 1;
    b.m_C3[b.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 0.5));
    return b;
}
std::unique_ptr<ON_Brep> square(double x0, double y0, double sx, double sy)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + sx), true);
    ps->SetExtents(1, ON_Interval(y0, y0 + sy), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}
ON_3dPoint mid(const ON_BrepEdge& e) { return e.PointAt(e.Domain().Mid()); }
// The edge whose middle is nearest p.
int edgeAt(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double d = 1e300;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (mid(b.m_E[i]).DistanceTo(p) < d) d = mid(b.m_E[i]).DistanceTo(p), best = i;
    return best;
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    void pickEdge(dn::ObjectId id, int e) { run.input(dn::Input::pickedEdge(id, e, mid(brep(id)->m_E[e]))); }
};
}  // namespace

TEST(edge_repair_1_3_rebuild_edges)
{
    const double tol = 0.001;
    // 1: the box with an edge 1 off: rebuilt, valid, closed, 6 faces, 12 edges.
    Session s;
    const auto bad = s.doc.add(broken(), -1, nullptr, true);
    CHECK(bad && s.doc.find(bad)->broken);
    s.doc.setSelection({bad});
    s.run.typed("RebuildEdges");
    CHECK(!s.run.active() && has(s.said, "Rebuilt 12 edges on 1 object. 1 object was not valid, now valid."));
    CHECK(!s.doc.find(bad)->broken);
    const dn::CheckResult r = dn::checkGeometry(*s.brep(bad), tol);
    CHECK(r.valid && r.summary == "valid. Closed solid, 6 faces, 12 edges.");
    // 3: undone: the broken one again.
    s.doc.undo();
    CHECK(s.doc.find(bad)->broken && !s.brep(bad)->IsValid());
    // 2: loose edges: back on their faces, the tolerances small again, no gap left to mention.
    const ON_Brep l = loose();
    CHECK(has(dn::checkGeometry(l, tol).summary, "1 edge joined with a gap (up to 0.5)"));
    const dn::RebuildEdgesResult rl = dn::rebuildEdges(l, tol);
    CHECK(rl.brep && rl.brep->IsValid());
    if (rl.brep) {
        const dn::CheckResult c = dn::checkGeometry(*rl.brep, tol);
        CHECK(c.valid && !has(c.summary, "gap"));
        double worst = 0;
        for (int e = 0; e < rl.brep->m_E.Count(); ++e) worst = std::max(worst, rl.brep->m_E[e].m_tolerance);
        CHECK(worst < 1e-6);
    }
    // A sphere's edges (a seam, two poles) come out the same: still valid and closed.
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    const dn::RebuildEdgesResult rb = dn::rebuildEdges(*ball, tol);
    CHECK(rb.brep && rb.brep->IsValid() && rb.brep->IsSolid() && dn::checkGeometry(*rb.brep, tol).valid);
}

TEST(edge_repair_4_5_extract_bad_srf)
{
    Session s;
    const auto bad = s.doc.add(broken(), -1, nullptr, true);
    s.doc.setSelection({bad});
    s.run.typed("ExtractBadSrf");
    // 4: the two faces along the moved edge come out, each its own object, selected; the rest is one polysurface.
    CHECK(has(s.said, "2 bad faces extracted from 1 object."));
    CHECK(s.doc.objects().size() == 3 && s.doc.selected().size() == 2);
    for (auto id : s.doc.selected()) CHECK(s.doc.find(id)->broken && s.brep(id)->m_F.Count() == 1);
    CHECK(s.brep(bad) && s.brep(bad)->m_F.Count() == 4 && s.brep(bad)->IsValid() && !s.doc.find(bad)->broken);
    // 5: all good: none, nothing changed.
    Session g;
    const auto good = g.doc.add(*box());
    const bool couldUndo = g.doc.canUndo();
    g.doc.setSelection({good});
    g.run.typed("ExtractBadSrf");
    CHECK(has(g.said, "No bad faces found.") && g.doc.objects().size() == 1 && g.doc.canUndo() == couldUndo);
}

TEST(edge_repair_6_8_split_merge)
{
    const double tol = 0.001;
    Session s;
    const auto id = s.doc.add(*box());
    // 6: an edge split at its middle: 13 edges, still a valid closed solid.
    const int e = edgeAt(*s.brep(id), P(5, 0, 0));
    s.run.typed("SplitEdge");
    s.pickEdge(id, e);
    s.run.input(dn::Input::picked(P(5, -0.3, 0)));  // off the edge: its nearest point
    CHECK(!s.run.active() && has(s.said, "The edge is split in two."));
    CHECK(s.brep(id)->m_E.Count() == 13 && s.brep(id)->IsSolid() && s.brep(id)->IsValid());
    // An end of the edge is not a place to split.
    s.said.clear();
    s.run.typed("SplitEdge");
    s.pickEdge(id, edgeAt(*s.brep(id), P(10, 5, 0)));
    s.run.input(dn::Input::picked(P(10, 0, 0)));
    CHECK(s.run.active() && has(s.said, "That is an end of the edge"));
    s.run.input(dn::Input::escape());
    // 7: one of the halves merged: 12 again.
    s.run.typed("MergeEdge");
    s.pickEdge(id, edgeAt(*s.brep(id), P(2.5, 0, 0)));
    CHECK(has(s.said, "2 edges merged into 1.") && s.brep(id)->m_E.Count() == 12 && s.brep(id)->IsValid());
    // At a corner of the box there is nothing to merge.
    s.said.clear();
    s.run.typed("MergeEdge");
    s.pickEdge(id, edgeAt(*s.brep(id), P(5, 0, 0)));
    CHECK(s.run.active() && has(s.said, "Nothing to merge"));
    s.run.input(dn::Input::escape());
    // 8: every edge split at its middle (24), MergeAllEdges: 12 again, none round a corner.
    ON_Brep b(*box());
    for (int k = 0; k < 12; ++k) {
        // Each original edge's middle: find the edge through it that is still whole (longer than 6).
        for (int i = 0; i < b.m_E.Count(); ++i) {
            const ON_BrepEdge& ed = b.m_E[i];
            if (ed.PointAtStart().DistanceTo(ed.PointAtEnd()) < 6) continue;
            std::string why;
            auto r = dn::splitEdgeAt(b, i, mid(ed), tol, why);
            CHECK(r != nullptr);
            if (r) b = *r;
            break;
        }
    }
    CHECK(b.m_E.Count() == 24 && b.IsValid());
    const auto twice = s.doc.add(b);
    s.doc.setSelection({twice});
    s.run.typed("MergeAllEdges");
    CHECK(has(s.said, "24 edges merged into 12 on 1 object.") && s.brep(twice)->m_E.Count() == 12 && s.brep(twice)->IsSolid());
}

TEST(edge_repair_9_11_join_edge)
{
    // 9: two squares, the edges facing each other 0.05 apart: asked, Yes: one polysurface, that edge no longer naked.
    Session s;
    const auto a = s.doc.add(*square(0, 0, 10, 10)), b = s.doc.add(*square(10.05, 0, 10, 10));
    s.run.typed("JoinEdge");
    s.pickEdge(a, edgeAt(*s.brep(a), P(10, 5)));
    s.pickEdge(b, edgeAt(*s.brep(b), P(10.05, 5)));
    CHECK(s.run.active() && s.run.promptLine().find("The edges are 0.05 apart. Join anyway?") != std::string::npos);
    s.run.typed("Yes");
    CHECK(!s.run.active() && has(s.said, "they were 0.05 apart") && s.doc.objects().size() == 1);
    const ON_Brep* j = s.brep(a);
    CHECK(j && j->m_F.Count() == 2 && j->IsValid());
    int naked = 0;
    for (int i = 0; i < j->m_E.Count(); ++i) naked += j->m_E[i].m_ti.Count() == 1;
    CHECK(naked == 6);
    // Check takes it as valid, joined with a gap.
    const dn::CheckResult r = dn::checkGeometry(*j, s.doc.absoluteTolerance());
    CHECK(r.valid && has(r.summary, "1 edge joined with a gap (up to 0.05)"));
    s.doc.undo();
    CHECK(s.doc.objects().size() == 2);
    // 10: No: nothing changes.
    s.run.typed("JoinEdge");
    s.pickEdge(a, edgeAt(*s.brep(a), P(10, 5)));
    s.pickEdge(b, edgeAt(*s.brep(b), P(10.05, 5)));
    s.run.typed("No");
    CHECK(!s.run.active() && s.doc.objects().size() == 2 && s.brep(a)->m_F.Count() == 1);
    // 11: edges not end to end (one along half of the other): not joined, SplitEdge first.
    Session h;
    const auto c = h.doc.add(*square(0, 0, 10, 10)), d = h.doc.add(*square(10, 0, 5, 5));
    h.run.typed("JoinEdge");
    h.pickEdge(c, edgeAt(*h.brep(c), P(10, 5)));
    h.pickEdge(d, edgeAt(*h.brep(d), P(10, 2.5)));
    CHECK(h.run.active() && has(h.said, "The edges do not run end to end: SplitEdge one of them first."));
    // Far apart: not joined.
    h.said.clear();
    h.pickEdge(d, edgeAt(*h.brep(d), P(15, 2.5)));
    CHECK(h.run.active() && has(h.said, "too far to join"));
    h.run.input(dn::Input::escape());
    CHECK(h.doc.objects().size() == 2);
}

TEST(edge_repair_12_broken_kept_out)
{
    // 12: SplitEdge on a broken object is refused, pointing to RebuildEdges.
    Session s;
    const auto bad = s.doc.add(broken(), -1, nullptr, true);
    s.run.typed("SplitEdge");
    s.pickEdge(bad, 3);
    CHECK(has(s.said, "1 selected object is not valid: Check tells why; RebuildEdges may repair it"));
    s.run.input(dn::Input::escape());
    // RebuildEdges and ExtractBadSrf themselves take it.
    s.doc.setSelection({bad});
    s.run.typed("RebuildEdges");
    CHECK(has(s.said, "now valid"));
}
