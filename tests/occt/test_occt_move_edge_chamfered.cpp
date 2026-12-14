// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The user's case (2026-12-03, from their history and their saved model): a box, its four top edges chamfered 4.4 by
// OCCT (flat faces, but degree 2 one way, their edges a little off the straight line between their corners), split
// round with six SplitFace cuts, then the split edge along the top moved up: "The solid would not close up again"
// (the faces MoveEdge made new have exact straight edges; the OCCT faces left as they were did not join them).
// Now the faces left alone are made again from their corners too. Built only with OCCT (dnurbs_occt_tests).
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/MoveEdge.h"
#include "core/PartsByIndex.h"
#include "core/ToolsFiles.h"
#include "core/commands/FilletEdgeCommand.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {
ON_3dPoint Q(double x, double y, double z) { return ON_3dPoint(x, y, z); }

// The flat face holding p, inside its corners' box.
int faceAt(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_Plane pl;
        if (!b.m_F[f].SurfaceOf()->IsPlanar(&pl, 1e-6) || std::abs(pl.DistanceTo(p)) > 1e-5) continue;
        const ON_BrepLoop* loop = b.m_F[f].OuterLoop();
        ON_BoundingBox bb;
        for (int t = 0; loop && t < loop->TrimCount(); ++t)
            if (const int vi = loop->Trim(t)->m_vi[0]; vi >= 0) bb.Set(b.m_V[vi].point, true);
        bb.m_min -= ON_3dVector(1e-5, 1e-5, 1e-5), bb.m_max += ON_3dVector(1e-5, 1e-5, 1e-5);
        if (bb.IsValid() && bb.IsPointIn(p)) return f;
    }
    return -1;
}
}  // namespace

TEST(occt_move_edge_after_chamfer_and_split)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::occt::installEdgeRounding();
    dn::FilletEdgeCommand::setBackground(false);
    dn::FilletEdgeCommand::resetOptions();
    const double x0 = -29.3756510417, x1 = 26.8014322917, y0 = -19.3307291667, y1 = 18.5865885417, h = 24.0794270833;
    const auto id = doc.add(*box(x0, y0, 0, x1, y1, h));
    auto brep = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    std::vector<int> top;
    for (int e = 0; e < brep()->m_E.Count(); ++e)
        if (brep()->m_E[e].PointAtStart().z > h - 1e-6 && brep()->m_E[e].PointAtEnd().z > h - 1e-6) top.push_back(e);
    CHECK(top.size() == 4);
    CHECK(dn::selectParts(doc, id, top, false, "set").empty());
    dn::CommandFilePlayer(run).play({{1, "ChamferEdge Distance=4.4 Style=Equal"}}, "test");
    CHECK(!run.active() && brep()->m_F.Count() == 10);
    const double y = -0.3720703125, c = 4.4;
    const ON_3dPoint ends[][2] = {
        {Q(x1 - c, y, h), Q(x1, y, h - c)}, {Q(x1, y, h - c), Q(x1, y, 0)}, {Q(x1, y, 0), Q(x0, y, 0)},
        {Q(x0, y, 0), Q(x0, y, h - c)},     {Q(x0, y, h - c), Q(x0 + c, y, h)}, {Q(x0 + c, y, h), Q(x1 - c, y, h)},
    };
    for (const auto& e : ends) {
        const ON_3dPoint mid = 0.5 * (e[0] + e[1]);
        const int f = faceAt(*brep(), mid);
        CHECK(f >= 0);
        run.typed("SplitFace");
        run.input(dn::Input::pickedFace(id, f, mid));
        run.input(dn::Input::picked(e[0]));
        run.input(dn::Input::picked(e[1]));
        CHECK(!run.active());
        if (run.active()) run.input(dn::Input::escape());
    }
    const ON_Brep base(*brep());
    CHECK(base.IsSolid() && base.m_F.Count() == 16 && base.m_V.Count() == 18);
    // The split edge along the top, up 8.74 (the user's move): a ridge.
    int ridge = -1;
    for (int e = 0; e < base.m_E.Count(); ++e) {
        const ON_3dPoint a = base.m_E[e].PointAtStart(), z = base.m_E[e].PointAtEnd();
        if (std::abs(a.y - y) < 1e-6 && std::abs(z.y - y) < 1e-6 && a.z > h - 1e-6 && z.z > h - 1e-6) ridge = e;
    }
    CHECK(ridge >= 0);
    auto up = dn::moveEdges(base, {ridge}, ON_3dVector(0, 0, 8.73676), 1e-3);
    CHECK(up.brep && up.brep->IsSolid());
    if (!up.brep) std::printf("    ridge up refused: %s\n", up.why.c_str());
    if (up.brep) CHECK(dn::brepVolume(*up.brep).value > dn::brepVolume(base).value + 100);
    // Every loop corner and loop edge moved 3 along each axis, each way: none refused.
    int refused = 0;
    const ON_3dVector dirs[] = {ON_3dVector(3, 0, 0), ON_3dVector(-3, 0, 0), ON_3dVector(0, 3, 0),
                                ON_3dVector(0, -3, 0), ON_3dVector(0, 0, 3), ON_3dVector(0, 0, -3)};
    auto vertexAt = [&](const ON_3dPoint& p) {
        for (int v = 0; v < base.m_V.Count(); ++v)
            if (base.m_V[v].point.DistanceTo(p) < 1e-5) return v;
        return -1;
    };
    for (const auto& e : ends)
        for (const auto& d : dirs)
            for (int both = 0; both < 2; ++both) {
                std::vector<ON_3dPoint> cs;
                for (int v = 0; v < base.m_V.Count(); ++v) cs.push_back(base.m_V[v].point);
                for (int k = 0; k <= both; ++k)
                    if (const int v = vertexAt(e[k]); v >= 0) cs[size_t(v)] += d;
                auto r = dn::moveCorners(base, cs, 1e-3);
                if (!r.brep) {
                    ++refused;
                    std::printf("    %s by %g,%g,%g refused: %s\n", both ? "edge" : "corner", d.x, d.y, d.z, r.why.c_str());
                }
            }
    CHECK(refused == 0);
}
