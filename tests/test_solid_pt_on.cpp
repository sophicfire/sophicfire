// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SolidPtOn (docs/commands/solid_pt_on.md, section 5).
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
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
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    const ON_Brep* brep(dn::ObjectId id) { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    // The number of the corner at p.
    int corner(dn::ObjectId id, const ON_3dPoint& p)
    {
        const auto pts = dn::controlPoints(*doc.find(id)->geometry);
        for (size_t i = 0; i < pts.size(); ++i)
            if (pts[i].DistanceTo(p) < 1e-6) return int(i);
        return -1;
    }
};
int twisted(const ON_Brep& b)
{
    int n = 0;
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (!b.m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) ++n;
    return n;
}
}  // namespace

TEST(solid_pt_on_corners)
{
    Session s;
    const auto id = s.doc.add(*box());
    // 1: eight corners.
    s.doc.select(id);
    s.type({"SolidPtOn"});
    CHECK(s.doc.pointsOn(id) && dn::controlPoints(*s.doc.find(id)->geometry).size() == 8);
    // 2: one top corner up 5: the top twists, the sides stay flat; 1125. The point stays picked, at its new place.
    const int k = s.corner(id, P(10, 10, 10));
    s.doc.selectPoint(id, k);
    s.type({"Move", "0,0,0", "0,0,5"});
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsSolid() && twisted(*b) == 1 && near(fineVolume(*b), 1125));
    CHECK(s.doc.isPointSelected(id, k));
    CHECK(s.corner(id, P(10, 10, 15)) == k);
    // 7: one undo.
    s.type({"Undo"});
    CHECK(near(fineVolume(*s.brep(id)), 1000));
}

TEST(solid_pt_on_frustum_and_edge)
{
    Session s;
    const auto id = s.doc.add(*box());
    s.doc.setPointsOn(id, true);
    // 3: the four top corners scaled by 0.5 about the top's middle: a frustum, every face flat.
    for (const auto& p : {P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}) s.doc.selectPoint(id, s.corner(id, p));
    s.type({"Scale", "5,5,10", "0.5"});
    const ON_Brep* f = s.brep(id);
    CHECK(f && f->IsSolid() && twisted(*f) == 0 && near(fineVolume(*f), (100 + 25 + 50) * 10.0 / 3));
    s.type({"Undo"});
    // 4: two neighbouring top corners (an edge) up 5: 1250, as MoveEdge.
    s.doc.clearPointSelection();
    for (const auto& p : {P(0, 10, 10), P(10, 10, 10)}) s.doc.selectPoint(id, s.corner(id, p));
    s.type({"Move", "0,0,0", "0,0,5"});
    CHECK(near(fineVolume(*s.brep(id)), 1250) && twisted(*s.brep(id)) == 0);
}

TEST(solid_pt_on_refused)
{
    Session s;
    // 5: a cylinder: not turned on.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    const auto cid = s.doc.add(*c);
    s.doc.select(cid);
    s.type({"SolidPtOn"});
    CHECK(!s.doc.pointsOn(cid));
    // 6: a corner dragged through the bottom: nothing changes, and why is said.
    const auto id = s.doc.add(*box());
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, s.corner(id, P(10, 10, 10)));
    s.type({"Move", "0,0,0", "0,0,-15"});
    CHECK(near(fineVolume(*s.brep(id)), 1000));
    CHECK(dn::pointsNotMovedWhy().find("too far") != std::string::npos);
}

// The user, 2026-12-03: a box cut round with SplitFace (a loop at x = 5 over the top, front, bottom and back), then its
// new corners and edges dragged: nothing moved (the faces either side of the loop got a fifth corner, and a face with
// more than four corners was refused). Now such a face is split into flat parts and the corners move.
#include "core/FaceEdit.h"
#include "core/MoveEdge.h"
namespace {
// The flat face holding p, inside its corners' box (box faces, axis-aligned).
int faceAt(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_Plane pl;
        if (!b.m_F[f].SurfaceOf()->IsPlanar(&pl, 1e-6) || std::abs(pl.DistanceTo(p)) > 1e-6) continue;
        const ON_BrepLoop* loop = b.m_F[f].OuterLoop();
        ON_BoundingBox bb;
        for (int t = 0; loop && t < loop->TrimCount(); ++t)
            if (const int vi = loop->Trim(t)->m_vi[0]; vi >= 0) bb.Set(b.m_V[vi].point, true);
        if (bb.IsValid() && bb.IsPointIn(p)) return f;
    }
    return -1;
}
std::unique_ptr<ON_Brep> loopCut()
{
    std::unique_ptr<ON_Brep> b = box();
    const struct { ON_3dPoint inside, a, z; } cuts[] = {
        {P(5, 5, 10), P(5, 0, 10), P(5, 10, 10)},  // top
        {P(5, 0, 5), P(5, 0, 0), P(5, 0, 10)},     // front
        {P(5, 5, 0), P(5, 0, 0), P(5, 10, 0)},     // bottom
        {P(5, 10, 5), P(5, 10, 0), P(5, 10, 10)},  // back
    };
    for (const auto& c : cuts) {
        const int f = faceAt(*b, c.inside);
        if (f < 0) return nullptr;
        dn::FaceEditResult r = dn::splitPlanarFace(*b, f, c.a, c.z, 1e-3);
        if (r.breps.size() != 1) return nullptr;
        b = std::move(r.breps[0]);
    }
    return b;
}
int vertexAt(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int v = 0; v < b.m_V.Count(); ++v)
        if (b.m_V[v].point.DistanceTo(p) < 1e-6) return v;
    return -1;
}
}  // namespace

TEST(solid_pt_on_after_loop_cut)
{
    auto b = loopCut();
    CHECK(b && b->IsSolid());
    if (!b) return;
    const double tol = 1e-3;
    auto moved = [&](std::initializer_list<ON_3dPoint> which, const ON_3dVector& by) {
        std::vector<ON_3dPoint> c;
        for (int v = 0; v < b->m_V.Count(); ++v) c.push_back(b->m_V[v].point);
        for (const auto& p : which) {
            const int v = vertexAt(*b, p);
            CHECK(v >= 0);
            if (v >= 0) c[size_t(v)] += by;
        }
        return dn::moveCorners(*b, c, tol);
    };
    // 1: the loop's corner on the top front edge pulled forward (out of the front face and the top).
    auto r1 = moved({P(5, 0, 10)}, ON_3dVector(0, -2, 0));
    CHECK(r1.brep && r1.brep->IsSolid());
    if (!r1.brep) std::printf("    1 refused: %s\n", r1.why.c_str());
    // 2: the same corner raised (a ridge point): the front face and the top meet it.
    auto r2 = moved({P(5, 0, 10)}, ON_3dVector(0, 0, 3));
    CHECK(r2.brep && r2.brep->IsSolid());
    if (!r2.brep) std::printf("    2 refused: %s\n", r2.why.c_str());
    // 3: the loop's top edge (both ends) raised 3: a gable roof; volume 1000 + 10 * 10 * 3 / 2.
    auto r3 = moved({P(5, 0, 10), P(5, 10, 10)}, ON_3dVector(0, 0, 3));
    CHECK(r3.brep && r3.brep->IsSolid());
    if (r3.brep) CHECK(near(fineVolume(*r3.brep), 1150));
    else std::printf("    3 refused: %s\n", r3.why.c_str());
    // 4: the loop's top edge slid along x by 2 (stays in the top plane): an off-centre split, volume unchanged.
    auto r4 = moved({P(5, 0, 10), P(5, 10, 10)}, ON_3dVector(2, 0, 0));
    CHECK(r4.brep && r4.brep->IsSolid());
    if (r4.brep) CHECK(near(fineVolume(*r4.brep), 1000));
    else std::printf("    4 refused: %s\n", r4.why.c_str());
    // 5: the whole loop pushed out along x... not a move of corners off their faces: the loop's front edge out by 2.
    auto r5 = moved({P(5, 0, 10), P(5, 0, 0)}, ON_3dVector(0, -2, 0));
    CHECK(r5.brep && r5.brep->IsSolid());
    if (r5.brep) CHECK(near(fineVolume(*r5.brep), 1000 + 10 * 10 * 2 / 2));
    else std::printf("    5 refused: %s\n", r5.why.c_str());
}

// Split over the top and the front only (not round): the back and the bottom keep one face each, with a fifth corner
// where the split line ends on their edge. Moving those corners (or the edge between them) used to be refused.
TEST(solid_pt_on_after_part_loop)
{
    std::unique_ptr<ON_Brep> b = box();
    for (const auto& c : {std::array<ON_3dPoint, 3>{P(5, 5, 10), P(5, 0, 10), P(5, 10, 10)},
                          std::array<ON_3dPoint, 3>{P(5, 0, 5), P(5, 0, 0), P(5, 0, 10)}}) {
        const int f = faceAt(*b, c[0]);
        CHECK(f >= 0);
        if (f < 0) return;
        dn::FaceEditResult r = dn::splitPlanarFace(*b, f, c[1], c[2], 1e-3);
        CHECK(r.breps.size() == 1);
        if (r.breps.size() != 1) return;
        b = std::move(r.breps[0]);
    }
    const double tol = 1e-3;
    auto moved = [&](std::initializer_list<ON_3dPoint> which, const ON_3dVector& by) {
        std::vector<ON_3dPoint> c;
        for (int v = 0; v < b->m_V.Count(); ++v) c.push_back(b->m_V[v].point);
        for (const auto& p : which)
            if (const int v = vertexAt(*b, p); v >= 0) c[size_t(v)] += by;
        return dn::moveCorners(*b, c, tol);
    };
    struct Case { const char* what; std::initializer_list<ON_3dPoint> pts; ON_3dVector by; };
    const Case cases[] = {
        {"back top corner up", {P(5, 10, 10)}, ON_3dVector(0, 0, 3)},
        {"back top corner out", {P(5, 10, 10)}, ON_3dVector(0, 2, 0)},
        {"bottom front corner down", {P(5, 0, 0)}, ON_3dVector(0, 0, -2)},
        {"top split edge up (a gable)", {P(5, 0, 10), P(5, 10, 10)}, ON_3dVector(0, 0, 3)},
        {"front split edge out", {P(5, 0, 10), P(5, 0, 0)}, ON_3dVector(0, -2, 0)},
    };
    for (const Case& c : cases) {
        auto r = moved(c.pts, c.by);
        CHECK(r.brep && r.brep->IsSolid() && fineVolume(*r.brep) > 0);
        if (!r.brep) std::printf("    %s refused: %s\n", c.what, r.why.c_str());
    }
}

// The user's own steps (2026-12-03, read from their history): a box, its four top edges chamfered 4.4, a loop of six
// SplitFace cuts at y = -0.372 round the long way, SolidPtOn, then the loop's corners dragged with the gumball: nothing
// moved. Replayed here with the same numbers.
TEST(solid_pt_on_user_chamfered_loop)
{
    Session s;
    s.type({"Box", "-29.3756510417,18.5865885417,0", "26.8014322917,-19.3307291667,0", "26.8014322917,-19.3307291667,24.0794270833"});
    const dn::ObjectId id = s.doc.objects().back().id;
    {
        const ON_Brep* b = s.brep(id);
        std::vector<std::pair<dn::ObjectId, int>> top;
        for (int e = 0; e < b->m_E.Count(); ++e)
            if (b->m_E[e].PointAtStart().z > 24 && b->m_E[e].PointAtEnd().z > 24) top.push_back({id, e});
        CHECK(top.size() == 4);
        s.doc.setEdgeParts(top);
        s.type({"ChamferEdge"});
        for (int i = 0; i < 4 && s.run.active(); ++i) {
            const std::string line = s.run.promptLine();
            std::printf("    chamfer prompt: %s\n", line.c_str());
            if (line.find("Distance") != std::string::npos && i == 0) s.type({"Distance=4.4"});
            else s.type({"Enter"});
        }
    }
    CHECK(s.brep(id)->m_F.Count() == 10);
    const double y = -0.3720703125;
    const struct { ON_3dPoint on, a, z; } cuts[] = {
        {P(24.0708, -0.2091, 22.41), P(22.4014322917, y, 24.0794270833), P(26.8014322917, y, 19.6794270833)},
        {P(26.8014322917, 3.445, 13.88), P(26.8014322917, y, 19.6794270833), P(26.8014322917, y, 0)},
        {P(24.354, -0.474, 0), P(26.8014322917, y, 0), P(-29.3756510417, y, 0)},
        {P(-29.3756510417, -0.955, 2.213), P(-29.3756510417, y, 0), P(-29.3756510417, y, 19.6794270833)},
        {P(-28.2598, -1.1746, 20.7953), P(-29.3756510417, y, 19.6794270833), P(-24.9756510417, y, 24.0794270833)},
        {P(-20.5612, -1.7979, 24.0794270833), P(-24.9756510417, y, 24.0794270833), P(22.4014322917, y, 24.0794270833)},
    };
    for (const auto& c : cuts) {
        const ON_3dPoint mid = 0.5 * (c.a + c.z);  // on the face (the clicks above are rounded)
        const int f = faceAt(*s.brep(id), mid);
        CHECK(f >= 0);
        s.type({"SplitFace"});
        s.run.input(dn::Input::pickedFace(id, f, mid));
        s.run.input(dn::Input::picked(c.a));
        s.run.input(dn::Input::picked(c.z));
        CHECK(!s.run.active());
        if (s.run.active()) s.type({"Escape"});
        std::printf("    cut: face %d, now %d faces %d corners; %s\n", f, s.brep(id)->m_F.Count(), s.brep(id)->m_V.Count(),
                    s.run.recentLog().empty() ? "" : s.run.recentLog().back().c_str());
    }
    const ON_Brep* cut = s.brep(id);
    CHECK(cut->IsSolid() && cut->m_F.Count() == 16 && cut->m_V.Count() == 18);
    s.doc.select(id);
    s.type({"SolidPtOn"});
    const auto pts = dn::controlPoints(*s.doc.find(id)->geometry);
    std::printf("    %zu control points (corners: 18)\n", pts.size());
    CHECK(pts.size() == 18);
    // The loop's six corners, moved together: along x by 5 (the loop slides along the box), then up by 3 (all of it).
    auto pickLoop = [&] {
        s.doc.clearPointSelection();
        const auto now = dn::controlPoints(*s.doc.find(id)->geometry);
        int n = 0;
        for (size_t i = 0; i < now.size(); ++i)
            if (std::abs(now[i].y - y) < 1e-6) s.doc.selectPoint(id, int(i)), ++n;
        return n;
    };
    CHECK(pickLoop() == 6);
    const double v0 = fineVolume(*s.brep(id));
    s.type({"Move", "0,0,0", "0,3,0"});
    std::printf("    slide: last message '%s'\n", (s.run.recentLog().empty() ? std::string() : s.run.recentLog().back()).c_str());
    CHECK(near(fineVolume(*s.brep(id)), v0));
    bool slid = false;
    for (const auto& p : dn::controlPoints(*s.doc.find(id)->geometry)) slid = slid || std::abs(p.y - (y + 3)) < 1e-6;
    CHECK(slid);
    s.type({"Undo"});
    // The top two corners of the loop only (a ridge up 3).
    s.doc.clearPointSelection();
    {
        const auto now = dn::controlPoints(*s.doc.find(id)->geometry);
        for (size_t i = 0; i < now.size(); ++i)
            if (std::abs(now[i].y - y) < 1e-6 && now[i].z > 24) s.doc.selectPoint(id, int(i));
    }
    s.type({"Move", "0,0,0", "0,0,3"});
    std::printf("    ridge: last message '%s'\n", (s.run.recentLog().empty() ? std::string() : s.run.recentLog().back()).c_str());
    CHECK(fineVolume(*s.brep(id)) > v0 + 1);
}

// Every loop corner and every loop edge of the user's solid moved 3 along x, y and z (each way): which are refused.
TEST(solid_pt_on_user_loop_all_moves)
{
    Session s;
    s.type({"Box", "-29.3756510417,18.5865885417,0", "26.8014322917,-19.3307291667,0", "26.8014322917,-19.3307291667,24.0794270833"});
    const dn::ObjectId id = s.doc.objects().back().id;
    {
        const ON_Brep* b = s.brep(id);
        std::vector<std::pair<dn::ObjectId, int>> top;
        for (int e = 0; e < b->m_E.Count(); ++e)
            if (b->m_E[e].PointAtStart().z > 24 && b->m_E[e].PointAtEnd().z > 24) top.push_back({id, e});
        s.doc.setEdgeParts(top);
        s.type({"ChamferEdge", "Distance=4.4", "Enter"});
        if (s.run.active()) s.type({"Enter"});
    }
    const double y = -0.3720703125;
    const ON_3dPoint ends[][2] = {
        {P(22.4014322917, y, 24.0794270833), P(26.8014322917, y, 19.6794270833)}, {P(26.8014322917, y, 19.6794270833), P(26.8014322917, y, 0)},
        {P(26.8014322917, y, 0), P(-29.3756510417, y, 0)}, {P(-29.3756510417, y, 0), P(-29.3756510417, y, 19.6794270833)},
        {P(-29.3756510417, y, 19.6794270833), P(-24.9756510417, y, 24.0794270833)}, {P(-24.9756510417, y, 24.0794270833), P(22.4014322917, y, 24.0794270833)},
    };
    for (const auto& c : ends) {
        const ON_3dPoint mid = 0.5 * (c[0] + c[1]);
        s.type({"SplitFace"});
        s.run.input(dn::Input::pickedFace(id, faceAt(*s.brep(id), mid), mid));
        s.run.input(dn::Input::picked(c[0]));
        s.run.input(dn::Input::picked(c[1]));
    }
    const ON_Brep base(*s.brep(id));
    CHECK(base.m_F.Count() == 16);
    int refused = 0, tried = 0;
    auto tryMove = [&](std::vector<ON_3dPoint> which, const ON_3dVector& by, const char* what) {
        std::vector<ON_3dPoint> c;
        for (int v = 0; v < base.m_V.Count(); ++v) c.push_back(base.m_V[v].point);
        for (const auto& p : which) c[size_t(vertexAt(base, p))] += by;
        auto r = dn::moveCorners(base, c, 1e-3);
        ++tried;
        if (!r.brep) {
            ++refused;
            std::printf("    %s by %g,%g,%g: %s\n", what, by.x, by.y, by.z, r.why.c_str());
        }
    };
    const ON_3dVector dirs[] = {ON_3dVector(3, 0, 0), ON_3dVector(-3, 0, 0), ON_3dVector(0, 3, 0), ON_3dVector(0, -3, 0), ON_3dVector(0, 0, 3), ON_3dVector(0, 0, -3)};
    for (const auto& c : ends)
        for (const auto& d : dirs) {
            tryMove({c[0]}, d, "corner");
            tryMove({c[0], c[1]}, d, "edge");
        }
    std::printf("    %d of %d refused\n", refused, tried);
}

