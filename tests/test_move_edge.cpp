// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveEdge (docs/commands/move_edge.md, section 5).
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/MoveEdge.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
// Volume from a fine mesh (a twisted face meshed coarsely is off by about one percent).
double fineVolume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.0005;
    s.maxAngle = 3;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// The edge whose middle is at m.
int edgeAt(const ON_Brep& b, const ON_3dPoint& m)
{
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].PointAt(b.m_E[e].Domain().Mid()).DistanceTo(m) < 1e-6) return e;
    return -1;
}
int twisted(const ON_Brep& b)
{
    int n = 0;
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (!b.m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) ++n;
    return n;
}
}  // namespace

TEST(move_edge_up_and_in)
{
    auto b = box();
    const int back = edgeAt(*b, P(5, 10, 10)), front = edgeAt(*b, P(5, 0, 10));
    CHECK(back >= 0 && front >= 0);
    // 1: the back top edge up 5: 1250, every face still flat.
    auto up = dn::moveEdges(*b, {back}, ON_3dVector(0, 0, 5), tol);
    CHECK(up.brep && up.brep->IsSolid() && near(dn::meshVolume(*up.brep), 1250) && twisted(*up.brep) == 0);
    // 2: in by 4 (towards -y): 800.
    auto in = dn::moveEdges(*b, {back}, ON_3dVector(0, -4, 0), tol);
    CHECK(in.brep && in.brep->IsSolid() && near(dn::meshVolume(*in.brep), 800));
    // 3: along itself by 3: the two end faces twist; still 1000.
    auto along = dn::moveEdges(*b, {back}, ON_3dVector(3, 0, 0), tol);
    CHECK(along.brep && along.brep->IsSolid() && near(fineVolume(*along.brep), 1000) && twisted(*along.brep) == 2);
    // 4: both top edges up 5: 1500.
    auto both = dn::moveEdges(*b, {back, front}, ON_3dVector(0, 0, 5), tol);
    CHECK(both.brep && near(dn::meshVolume(*both.brep), 1500));
    // 5: down 15, through the bottom: refused.
    auto through = dn::moveEdges(*b, {back}, ON_3dVector(0, 0, -15), tol);
    CHECK(!through.brep && !through.why.empty());
}

TEST(move_edge_refused)
{
    // 6: a cylinder's edge.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    auto r = dn::moveEdges(*c, {0}, ON_3dVector(0, 0, 2), tol);
    CHECK(!r.brep && !r.why.empty());
}

TEST(move_edge_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box());
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    const int back = edgeAt(*b, P(5, 10, 10));
    run.typed("MoveEdge");
    CHECK(run.active() && run.prompt().pickEdges);
    run.input(dn::Input::pickedEdge(id, back, P(5, 10, 10)));
    run.input(dn::Input::enter());
    run.input(dn::Input::picked(P(5, 10, 10)));
    CHECK(!run.preview(P(5, 10, 15)).curves.empty());
    run.input(dn::Input::picked(P(5, 10, 15)));
    CHECK(!run.active() && doc.objects().size() == 1);
    const ON_Brep* r = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(r && r->IsSolid() && near(dn::meshVolume(*r), 1250));
    // 7: one undo.
    run.typed("Undo");
    const ON_Brep* u = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(u && near(dn::meshVolume(*u), 1000));
    // A box takes in edges: both top long edges, up 5.
    run.typed("MoveEdge");
    const ON_Brep* now = ON_Brep::Cast(doc.find(id)->geometry.get());
    run.input(dn::Input::pickedEdges({{id, edgeAt(*now, P(5, 10, 10))}, {id, edgeAt(*now, P(5, 0, 10))}}));
    run.input(dn::Input::enter());
    run.typed("0,0,0");
    run.typed("0,0,5");
    const ON_Brep* t = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(!run.active() && t && near(dn::meshVolume(*t), 1500));
}

TEST(move_untrimmed_edge)
{
    // docs/commands/move_untrimmed_edge.md: the same as MoveEdge under its own name.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box());
    const int back = edgeAt(*ON_Brep::Cast(doc.find(id)->geometry.get()), P(5, 10, 10));
    run.typed("MoveUntrimmedEdge");
    CHECK(run.active() && run.prompt().pickEdges);
    run.input(dn::Input::pickedEdge(id, back, P(5, 10, 10)));
    run.input(dn::Input::enter());
    run.typed("0,0,0");
    run.typed("0,0,5");
    CHECK(!run.active() && near(dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 1250));
    run.typed("Undo");
    CHECK(near(dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 1000));
}

// The user, 2026-12-03 ("用这个move edge 命令 ... 也没有操作轴"): once the edges are picked, MoveEdge shows three arrows
// at the last edge's middle, as a gumball's (out of the solid, and into each of its two faces); a drag on one moves the
// edges along it and the release makes it. Two points still work.
#include "core/DirectEdit.h"
TEST(move_edge_arrows)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box());
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    const int e = edgeAt(*b, P(5, 10, 10));  // the top back edge
    CHECK(e >= 0);
    run.typed("MoveEdge");
    run.input(dn::Input::pickedEdge(id, e, P(5, 10, 10)));
    run.input(dn::Input::enter());
    CHECK(run.active() && run.prompt().moreHandles.size() == 3);
    if (run.prompt().moreHandles.size() != 3) return;
    // Arrow 0 points out between the top and the back: (0, 1, 1) / sqrt 2.
    const auto out = run.prompt().moreHandles[0];
    CHECK(std::abs(out.dir.y - std::sqrt(0.5)) < 1e-6 && std::abs(out.dir.z - std::sqrt(0.5)) < 1e-6);
    // The arrow into the top face (0, -1, 0): grab it at its tip, drag 3 along it (a ray looking straight down).
    int intoTop = -1;
    for (size_t i = 0; i < run.prompt().moreHandles.size(); ++i)
        if (run.prompt().moreHandles[i].dir.y < -0.99) intoTop = int(i);
    CHECK(intoTop >= 1);
    if (intoTop < 1) return;
    auto drag = [&](double y, int part) {
        run.setCursorRay(ON_Line(P(5, y, 50), P(5, y, -50)), {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        in.text = "arrow " + std::to_string(intoTop);
        run.input(in);
    };
    drag(9, 0);
    drag(7.5, 1);
    CHECK(run.active() && !run.preview(ON_3dPoint::UnsetPoint).curves.empty());
    drag(6, 2);
    CHECK(!run.active());
    // The top back edge now at y = 7 (moved 3 into the top): the back face leans, volume 1000 - 10 * 10 * 3 / 2.
    const ON_Brep* r = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(r && r->IsSolid() && near(fineVolume(*r), 850));
    // Undo: one step.
    run.typed("Undo");
    CHECK(near(fineVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 1000));
}

// Edges picked on their own (Face/Edge mode) moved with the gumball: the frame on the last edge, the move applied, the
// edges picked again on the result.
TEST(move_edge_picked_edges_gumball)
{
    dn::Document doc;
    const auto id = doc.add(*box());
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    const int e = edgeAt(*b, P(5, 10, 10));
    doc.setEdgeParts({{id, e}});
    const ON_Plane f = dn::edgePartsFrame(doc);
    CHECK(f.IsValid() && f.origin.DistanceTo(P(5, 10, 10)) < 1e-9);
    CHECK(std::abs(f.zaxis.y - std::sqrt(0.5)) < 1e-6 && std::abs(f.zaxis.z - std::sqrt(0.5)) < 1e-6);
    CHECK(!dn::edgeDragPreview(doc, ON_3dVector(0, 0, 5)).shapes.empty());
    const dn::EdgeDragApplied a = dn::applyEdgeDrag(doc, ON_3dVector(0, 0, 5));
    CHECK(a.changed == 1);
    const ON_Brep* r = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(r && r->IsSolid() && near(fineVolume(*r), 1250));
    CHECK(doc.edgeParts().size() == 1);
    if (doc.edgeParts().size() == 1) {
        const ON_BrepEdge& moved = r->m_E[doc.edgeParts()[0].second];
        CHECK(moved.PointAt(moved.Domain().ParameterAt(0.5)).DistanceTo(P(5, 10, 15)) < 1e-6);
    }
    // Pulled back through the solid: refused, nothing changed.
    const dn::EdgeDragApplied no = dn::applyEdgeDrag(doc, ON_3dVector(0, 0, -40));
    CHECK(no.changed == 0 && !no.why.empty());
}
