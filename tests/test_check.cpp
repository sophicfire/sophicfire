// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Check, SelBadObjects (docs/commands/check.md, section 5).
#include <cmath>
#include <filesystem>
#include <memory>

#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box(double x0 = 0)
{
    ON_3dPoint c[8] = {P(x0, 0, 0), P(x0 + 10, 0, 0), P(x0 + 10, 10, 0), P(x0, 10, 0),
                       P(x0, 0, 10), P(x0 + 10, 0, 10), P(x0 + 10, 10, 10), P(x0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// A box whose edges are loose (an edge tolerance of 1, as some imported files have) with one edge's curve moved 0.5 off
// its faces: openNURBS takes it (within the edge's tolerance), Check does not (farther than 10 x the model's).
ON_Brep loose(double x0 = 0)
{
    ON_Brep b(*box(x0));
    for (int e = 0; e < b.m_E.Count(); ++e) b.m_E[e].m_tolerance = 1;
    for (int t = 0; t < b.m_T.Count(); ++t) b.m_T[t].m_tolerance[0] = b.m_T[t].m_tolerance[1] = 1;
    for (int v = 0; v < b.m_V.Count(); ++v) b.m_V[v].m_tolerance = 1;
    b.m_C3[b.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 0.5));
    return b;
}
// A box with one edge's curve moved 1 off its faces.
ON_Brep broken(double x0 = 0)
{
    ON_Brep b(*box(x0));
    b.m_C3[b.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 1));
    return b;
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
}  // namespace

TEST(check_1_to_5_reports)
{
    const double tol = 0.001;
    // 1: a box.
    dn::CheckResult r = dn::checkGeometry(*box(), tol);
    CHECK(r.valid && r.summary == "valid. Closed solid, 6 faces, 12 edges.");
    // 2: without its top.
    ON_Brep open(*box());
    for (int f = 0; f < open.m_F.Count(); ++f)
        if (std::abs(open.m_F[f].BoundingBox().m_min.z - 10) < 1e-9) {
            open.DeleteFace(open.m_F[f], true);
            break;
        }
    open.Compact();
    r = dn::checkGeometry(open, tol);
    CHECK(r.valid && has(r.summary, "Open: 4 naked edges, 5 faces"));
    // 3: an edge moved 1 off its faces: not valid, with a reason and openNURBS's words or where it is off.
    r = dn::checkGeometry(broken(), tol);
    CHECK(!r.valid && has(r.summary, "NOT valid — an edge does not lie on its face (off by 1)") && !r.details.empty());
    // Loose edges openNURBS lets pass, half a unit off but within their own tolerance (1): valid, joined with a gap
    // (as JoinEdge leaves them; docs/commands/edge_repair.md).
    const ON_Brep l = loose();
    CHECK(l.IsValid());
    r = dn::checkGeometry(l, tol);
    CHECK(r.valid && has(r.summary, "1 edge joined with a gap (up to 0.5)"));
    // Off by more than its own tolerance: not valid here (openNURBS checks only the ends).
    ON_Brep tight = loose();
    for (int e = 0; e < tight.m_E.Count(); ++e) tight.m_E[e].m_tolerance = 0.3;
    r = dn::checkGeometry(tight, tol);
    CHECK(!r.valid && has(r.summary, "an edge does not lie on its face") && has(r.summary, "off by 0.5"));
    // 4: a flat face whose outline has a segment 0.002 long: valid, one very short edge.
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0.002, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    const ON_PolylineCurve outline(pts);
    auto faces = dn::planarSurfaces({&outline}, ON_3dVector::ZAxis, tol);
    CHECK(faces.breps.size() == 1);
    if (!faces.breps.empty()) {
        r = dn::checkGeometry(*faces.breps[0], tol);
        CHECK(r.valid && has(r.summary, "1 very short edge (the shortest 0.002)"));
    }
    // 5: a curve and a mesh.
    r = dn::checkGeometry(ON_LineCurve(P(0, 0), P(3, 4)), tol);
    CHECK(r.valid && r.summary == "valid. Open, 5 long.");
    ON_Mesh m;
    for (const auto& p : {P(0, 0), P(1, 0), P(1, 1), P(0, 1)}) m.m_V.Append(ON_3fPoint(p));
    ON_MeshFace f;
    f.vi[0] = 0, f.vi[1] = 1, f.vi[2] = 2, f.vi[3] = 3;
    m.m_F.Append(f);
    r = dn::checkGeometry(m, tol);
    CHECK(r.valid && r.summary == "valid. Open, 1 face.");
}

TEST(check_6_to_8_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto good1 = doc.add(*box(0)), good2 = doc.add(*box(20));
    // 7: all good: SelBadObjects finds none, the selection stays.
    doc.setSelection({good1});
    run.typed("SelBadObjects");
    CHECK(doc.selected().size() == 1 && has(said, "No bad objects found."));
    // 6: one bad among them: it alone is added.
    const auto bad = doc.add(broken(40), -1, nullptr, true);  // (taken in only as broken)
    CHECK(bad != 0 && doc.add(broken(60)) == 0);
    doc.clearSelection();
    run.typed("SelBadObjects");
    CHECK(doc.selected().size() == 1 && doc.isSelected(bad));
    // Check on the three: a line saying how many, the bad one, then the good ones (few).
    said.clear();
    doc.setSelection({good1, good2, bad});
    run.typed("Check");
    CHECK(!run.active() && has(said, "3 objects checked: 2 valid, 1 not valid.") && has(said, "NOT valid"));
    CHECK(has(said, "valid. Closed solid, 6 faces, 12 edges."));
    CHECK(!doc.canUndo() || doc.objects().size() == 3);
    // 8: fifteen good ones: the count only, not each.
    std::vector<dn::ObjectId> many;
    for (int i = 0; i < 15; ++i) many.push_back(doc.add(*box(100 + 20 * i)));
    said.clear();
    doc.setSelection(many);
    run.typed("Check");
    CHECK(has(said, "15 objects checked: 15 valid, 0 not valid.") && !has(said, "Closed solid"));
}
