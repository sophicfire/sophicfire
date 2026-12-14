// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37E (docs/commands/batch37_plan.md): MoveEdge, Shell, SplitFace, FoldFace, MergeCoplanarFace, MoveHole,
// RoundHole, DupEdge and UnjoinEdge start with the faces or edges picked before them (MCP's select_parts), as OffsetFace,
// DraftFace, MoveFace and RemoveFeature do since card 37B.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/HoleEdit.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void line(const std::string& text)
    {
        said.clear();
        dn::CommandFilePlayer player(run);
        player.play({{1, text}}, "test");
    }
    dn::ObjectId box(double x = 10, double y = 10, double z = 10)
    {
        ON_3dPoint c[8] = {P(0, 0, 0), P(x, 0, 0), P(x, y, 0), P(0, y, 0), P(0, 0, z), P(x, 0, z), P(x, y, z), P(0, y, z)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        return doc.add(*b);
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    // The face whose middle is highest (the top).
    int top(dn::ObjectId id) const
    {
        const ON_Brep* b = brep(id);
        int best = -1;
        for (int f = 0; b && f < b->m_F.Count(); ++f)
            if (best < 0 || b->m_F[f].BoundingBox().Center().z > b->m_F[best].BoundingBox().Center().z) best = f;
        return best;
    }
    // An edge with both ends at height z and y (an edge along x).
    int edgeAt(dn::ObjectId id, double y, double z) const
    {
        const ON_Brep* b = brep(id);
        for (int e = 0; b && e < b->m_E.Count(); ++e) {
            const ON_3dPoint a = b->m_E[e].PointAtStart(), c = b->m_E[e].PointAtEnd();
            if (std::abs(a.z - z) < 1e-6 && std::abs(c.z - z) < 1e-6 && std::abs(a.y - y) < 1e-6 && std::abs(c.y - y) < 1e-6) return e;
        }
        return -1;
    }
};

}  // namespace

TEST(batch37e_preselected_edges)
{
    dn::initOpenNurbs();
    {
        Session s;
        const auto id = s.box();
        s.doc.setEdgeParts({{id, s.edgeAt(id, 0, 10)}, {id, s.edgeAt(id, 10, 10)}});
        s.line("DupEdge Enter");
        CHECK(!s.run.active() && s.doc.objects().size() == 3);
    }
    {
        Session s;
        const auto id = s.box();
        s.doc.setEdgeParts({{id, s.edgeAt(id, 0, 10)}});
        s.line("UnjoinEdge Enter");
        CHECK(!s.run.active() && has(s.said, "1 edge unjoined"));
    }
    {
        Session s;
        const auto id = s.box();
        s.doc.setEdgeParts({{id, s.edgeAt(id, 0, 10)}});
        s.line("MoveEdge Enter 0,0,10 0,-2,10");
        CHECK(!s.run.active() && has(s.said, "1 edge moved"));
        CHECK(s.brep(id) && s.brep(id)->BoundingBox().m_min.y < -1.9);
    }
}

TEST(batch37e_preselected_faces)
{
    dn::initOpenNurbs();
    {
        // SplitFace: the top picked, then the line across it; MergeCoplanarFace: the two halves picked merge back.
        Session s;
        const auto id = s.box();
        s.doc.setFaceParts({{id, s.top(id)}});
        s.line("SplitFace 0,5,10 10,5,10");
        CHECK(!s.run.active() && has(s.said, "Face split in two") && s.brep(id)->m_F.Count() == 7);
        std::vector<std::pair<dn::ObjectId, int>> tops;
        for (int f = 0; f < s.brep(id)->m_F.Count(); ++f)
            if (s.brep(id)->m_F[f].BoundingBox().m_min.z > 9.999) tops.push_back({id, f});
        CHECK(tops.size() == 2);
        s.doc.setFaceParts(tops);
        s.line("MergeCoplanarFace");
        CHECK(!s.run.active() && has(s.said, "Faces merged") && s.brep(id)->m_F.Count() == 6);
    }
    {
        Session s;
        const auto id = s.box();
        s.doc.setFaceParts({{id, s.top(id)}});
        s.line("Shell Thickness=1 Enter");
        CHECK(!s.run.active() && has(s.said, "1 opening"));
    }
    {
        Session s;
        const auto id = s.box();
        s.doc.setFaceParts({{id, s.top(id)}});
        s.line("FoldFace 0,5,10 10,5,10 5,8,10 20");
        CHECK(!s.run.active() && has(s.said, "Face folded"));
    }
    {
        // RoundHole: the picked top waits for Enter (the options first), then a hole in its middle; MoveHole takes the
        // hole's rim edge picked before it.
        Session s;
        const auto id = s.box();
        s.doc.setFaceParts({{id, s.top(id)}});
        s.line("RoundHole Diameter=2 Depth=Through Enter");
        CHECK(!s.run.active() && has(s.said, "1 hole made") && s.brep(id)->m_F.Count() == 7);
        int rim = -1;
        const ON_Brep* b = s.brep(id);
        for (int e = 0; b && e < b->m_E.Count(); ++e)
            if (b->m_E[e].BoundingBox().m_min.z > 9.999 && b->m_E[e].BoundingBox().Diagonal().Length() < 3) rim = e;
        CHECK(rim >= 0);
        s.doc.setEdgeParts({{id, rim}});
        {
            std::string why;
            const bool hole = b && dn::holeAt(*b, rim, 1e-3, why).has_value();
            std::printf("    rim %d, picked %zu, a hole: %d %s\n", rim, s.doc.edgeParts().size(), int(hole), why.c_str());
        }
        s.line("MoveHole Enter 5,5,10 3,5,10");
        CHECK(!s.run.active());
        const ON_Brep* moved = s.brep(id);
        bool shifted = false;
        for (int f = 0; moved && f < moved->m_F.Count(); ++f) {
            const ON_BoundingBox bb = moved->m_F[f].BoundingBox();
            if (bb.Diagonal().z > 9 && bb.Diagonal().x < 3) shifted = std::abs(bb.Center().x - 3) < 0.01;
        }
        std::printf("    MoveHole: %s", s.said.c_str());
        CHECK(shifted);
    }
}
