// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 29C (docs/commands/mcp_ai_round3.md, section 4 rows 9-12): a mesh's and a SubD's faces, edges and vertices by
// index. A SubD box's six faces listed, each the index a Ctrl+Shift pick of it gives; an edge picked by index and creased;
// InsertEdge given an edge by index; a mesh face given to ExtractMeshFaces; a mesh of about ten thousand faces listed
// facing up only, a page at a time, and nearest a point first; what is refused, changing nothing.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/ObjectInfo.h"
#include "core/SubDPicking.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said = m; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    const ON_SubD* subd(dn::ObjectId id) const { return ON_SubD::Cast(doc.find(id)->geometry.get()); }
    dn::Info list(dn::ObjectId id, dn::PartKind k, int from = 0, const dn::PartsFilter& f = {}) const
    {
        return dn::listMeshSubDParts(doc, *doc.find(id), k, from, dn::kMaxRows, f);
    }
    // send_input part= as the window gives it.
    bool part(dn::ObjectId id, dn::PartKind k, int i)
    {
        const dn::PartGiven g = dn::meshSubDPartInput(doc, run.prompt(), id, k, i);
        if (!g.why.empty()) {
            said = g.why;
            return false;
        }
        if (g.pick) {
            doc.clearSelection();
            doc.selectSubDPart(*g.pick, true);
        } else
            run.input(*g.input);
        return true;
    }
};

const std::vector<dn::Info>& rows(const dn::Info& r, const char* key)
{
    static const std::vector<dn::Info> none;
    const dn::Info* l = r.get(key);
    return l ? l->list : none;
}

ON_3dPoint pointOf(const dn::Info& v) { return ON_3dPoint(v.list[0].number, v.list[1].number, v.list[2].number); }
int intOf(const dn::Info* v) { return v ? int(v->number) : -1; }
bool flag(const dn::Info& row, const char* key) { return row.get(key) && row.get(key)->flag; }

// A sphere mesh of nu * (nv - 2) quads and 2 nu triangles at the poles, faces turning anticlockwise seen from outside.
ON_Mesh sphereMesh(double r, int nu, int nv)
{
    ON_Mesh m;
    m.m_V.Append(ON_3fPoint(0, 0, float(r)));  // north pole
    for (int j = 1; j < nv; ++j) {
        const double phi = ON_PI * j / nv;
        for (int i = 0; i < nu; ++i) {
            const double th = 2 * ON_PI * i / nu;
            m.m_V.Append(ON_3fPoint(float(r * std::sin(phi) * std::cos(th)), float(r * std::sin(phi) * std::sin(th)), float(r * std::cos(phi))));
        }
    }
    const int south = m.m_V.Count();
    m.m_V.Append(ON_3fPoint(0, 0, float(-r)));
    auto at = [&](int j, int i) { return 1 + (j - 1) * nu + (i % nu); };
    for (int i = 0; i < nu; ++i) {
        ON_MeshFace& f = m.m_F.AppendNew();
        f.vi[0] = 0, f.vi[1] = at(1, i), f.vi[2] = at(1, i + 1), f.vi[3] = f.vi[2];
    }
    for (int j = 1; j < nv - 1; ++j)
        for (int i = 0; i < nu; ++i) {
            ON_MeshFace& f = m.m_F.AppendNew();
            f.vi[0] = at(j, i), f.vi[1] = at(j + 1, i), f.vi[2] = at(j + 1, i + 1), f.vi[3] = at(j, i + 1);
        }
    for (int i = 0; i < nu; ++i) {
        ON_MeshFace& f = m.m_F.AppendNew();
        f.vi[0] = at(nv - 1, i), f.vi[1] = south, f.vi[2] = at(nv - 1, i + 1), f.vi[3] = f.vi[2];
    }
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

// Row 9: a SubD box's six faces, one row each; the top face is the index a Ctrl+Shift click on it picks.
TEST(mesh29c_subd_box_faces_match_picks)
{
    Session s;
    s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
    const dn::ObjectId id = s.last();
    CHECK(id && s.subd(id));
    const dn::Info faces = s.list(id, dn::PartKind::Face);
    CHECK(intOf(faces.get("faces_total")) == 6);
    CHECK(rows(faces, "faces").size() == 6);
    CHECK(!faces.get("next"));
    int top = -1;
    for (const auto& row : rows(faces, "faces")) {
        CHECK(row.get("centre") && row.get("normal") && rows(row, "neighbours").size() == 4 && rows(row, "corners").size() == 4);
        if (pointOf(*row.get("normal")).z > 0.99) top = intOf(row.get("index"));
    }
    CHECK(top >= 0);
    // A Ctrl+Shift click from above at the top face's middle (a Top view, 20 pixels a unit).
    const dn::Projector top20 = [](const ON_3dPoint& p) { return ON_2dPoint(p.x * 20, p.y * 20); };
    const auto pick = dn::pickSubDPart(s.doc, top20, [](const ON_3dPoint& p) { return 100 - p.z; }, ON_2dPoint(100, 100), dn::SubDPickFaces);
    CHECK(pick && pick.part.kind == dn::SubDPartFace);
    s.doc.selectSubDPart(pick.part, true);
    CHECK(dn::pickedSubDIndices(s.doc, id, dn::PartKind::Face) == std::vector<int>{top});
    const dn::Info again = s.list(id, dn::PartKind::Face);
    CHECK(rows(again, "picked").size() == 1 && intOf(&rows(again, "picked")[0]) == top);
    // And every face picked by index is the one picked by id: select_parts and the picks agree both ways.
    for (int f = 0; f < 6; ++f) {
        CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {f}, dn::PartKind::Face, "set").why.empty());
        CHECK(dn::pickedSubDIndices(s.doc, id, dn::PartKind::Face) == std::vector<int>{f});
    }
    // Twelve edges, none creased (a closed box), eight vertices.
    const dn::Info edges = s.list(id, dn::PartKind::Edge);
    CHECK(rows(edges, "edges").size() == 12);
    for (const auto& row : rows(edges, "edges")) CHECK(!flag(row, "creased") && !flag(row, "open") && rows(row, "faces").size() == 2);
    const dn::Info verts = s.list(id, dn::PartKind::Vertex);
    CHECK(rows(verts, "vertices").size() == 8);
    for (const auto& row : rows(verts, "vertices")) CHECK(rows(row, "neighbours").size() == 3 && rows(row, "faces").size() == 3);
}

// Row 10: one edge picked by index, then Crease: that edge, and only that one, is creased.
TEST(mesh29c_subd_select_edge_crease)
{
    Session s;
    s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
    const dn::ObjectId id = s.last();
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {3}, dn::PartKind::Edge, "set").why.empty());
    CHECK(dn::pickedSubDIndices(s.doc, id, dn::PartKind::Edge) == std::vector<int>{3});
    s.line("Crease");
    CHECK(!s.run.active());
    const dn::Info edges = s.list(id, dn::PartKind::Edge);
    int creased = 0;
    for (const auto& row : rows(edges, "edges"))
        if (flag(row, "creased")) {
            ++creased;
            CHECK(intOf(row.get("index")) == 3);
        }
    CHECK(creased == 1);
    // Crease collecting parts: part= adds an edge to its picks, Enter creases it.
    s.doc.clearPointSelection();
    s.line("Crease");
    CHECK(s.run.active() && s.run.prompt().selectObjects && (s.run.prompt().subdParts & dn::SubDPickEdges));
    CHECK(s.part(id, dn::PartKind::Edge, 7));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    creased = 0;
    const dn::Info after = s.list(id, dn::PartKind::Edge);  // kept: rows() refers into it
    for (const auto& row : rows(after, "edges"))
        if (flag(row, "creased")) ++creased;
    CHECK(creased == 2);
}

// Row 11: InsertEdge waiting for an edge gets one by index, as a click on it: the ring is cut (6 faces become 10).
TEST(mesh29c_subd_insert_edge_part)
{
    Session s;
    s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
    const dn::ObjectId id = s.last();
    s.line("InsertEdge Type=Ring");
    CHECK(s.run.active() && (s.run.prompt().subdParts & dn::SubDPickEdges) && !s.run.prompt().selectObjects);
    // A face is not what it asks for; a wrong index neither: nothing given.
    CHECK(!s.part(id, dn::PartKind::Face, 0) && s.said.find("not asking for a SubD face") != std::string::npos);
    CHECK(!s.part(id, dn::PartKind::Edge, 12) && s.said.find("has no edge 12") != std::string::npos);
    CHECK(s.part(id, dn::PartKind::Edge, 0));
    if (s.run.active()) s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(intOf(s.list(id, dn::PartKind::Face).get("faces_total")) == 10);
}

// A mesh face by index for ExtractMeshFaces (send_input part=), and several at once (select_parts, as a box would).
TEST(mesh29c_mesh_extract_faces_by_index)
{
    Session s;
    s.line("MeshBox 0,0,0 10,10,0 10");
    const dn::ObjectId id = s.last();
    CHECK(id && ON_Mesh::Cast(s.doc.find(id)->geometry.get()));
    const int total = intOf(s.list(id, dn::PartKind::Face).get("faces_total"));
    CHECK(total >= 6);
    // Batch 30C (docs/commands/ai_native_schema.md): with no command waiting a mesh's faces are picked on their own (for
    // Delete, DeleteMeshFaces, ExtractMeshFaces; tests/test_batch30_selftest.cpp); its edges still need a command.
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {0}, dn::PartKind::Face, "set").why.empty() && s.doc.meshFaceParts().size() == 1);
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {0}, dn::PartKind::Edge, "set").why.find("start it first") != std::string::npos);
    s.doc.clearSelection();  // the pick dropped: ExtractMeshFaces below asks for its faces
    s.line("ExtractMeshFaces");
    CHECK(s.run.active() && s.run.prompt().pickMeshFaces);
    CHECK(!s.part(id, dn::PartKind::Edge, 0));  // an edge is not asked for
    CHECK(s.part(id, dn::PartKind::Face, 0));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 2);
    // Two more faces of what is left, given at once.
    const dn::ObjectId rest = s.doc.objects().front().id;
    s.line("ExtractMeshFaces");
    const dn::PartsPicked p = dn::selectMeshSubDParts(s.doc, &s.run.prompt(), rest, {0, 1}, dn::PartKind::Face, "set");
    CHECK(p.why.empty() && p.input && p.input->parts.size() == 2);
    s.run.input(*p.input);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 3);
}

// Row 12: a mesh of about ten thousand faces listed facing up only, 500 a page; and nearest a point first.
TEST(mesh29c_big_mesh_filters)
{
    Session s;
    const dn::ObjectId id = s.doc.add(sphereMesh(10, 100, 101));
    const dn::Info all = s.list(id, dn::PartKind::Face);
    const int total = intOf(all.get("faces_total"));
    CHECK(total == 10100);
    CHECK(rows(all, "faces").size() == 500 && intOf(all.get("next")) == 500);
    dn::PartsFilter up;
    up.normal = ON_3dVector(0, 0, 1);
    const dn::Info first = s.list(id, dn::PartKind::Face, 0, up);
    const int matched = intOf(first.get("matched"));
    CHECK(matched > 500 && matched < total / 4);  // a cap of 30 degrees round the top
    int seen = 0;
    for (int from = 0; from >= 0;) {
        const dn::Info page = s.list(id, dn::PartKind::Face, from, up);
        for (const auto& row : rows(page, "faces")) {
            const ON_3dVector n = pointOf(*row.get("normal")) - ON_3dPoint::Origin;
            CHECK(n.z >= std::cos(30 * ON_PI / 180) - 1e-6);
            CHECK(pointOf(*row.get("centre")).z > 8);
            ++seen;
        }
        from = page.get("next") ? intOf(page.get("next")) : -1;
    }
    CHECK(seen == matched);
    // Nearest the side point (10, 0, 0) first, five of them.
    dn::PartsFilter near;
    near.near = ON_3dPoint(10, 0, 0);
    near.count = 5;
    const dn::Info n = s.list(id, dn::PartKind::Face, 0, near);
    CHECK(rows(n, "faces").size() == 5 && !n.get("next"));
    double last = -1;
    for (const auto& row : rows(n, "faces")) {
        const double d = row.get("distance")->number;
        CHECK(d >= last && d < 1);
        last = d;
    }
    // Vertices nearest the north pole: the pole itself first.
    near.near = ON_3dPoint(0, 0, 10);
    near.count = 1;
    const dn::Info v = s.list(id, dn::PartKind::Vertex, 0, near);
    CHECK(rows(v, "vertices").size() == 1 && pointOf(*rows(v, "vertices")[0].get("point")).DistanceTo(ON_3dPoint(0, 0, 10)) < 1e-4);
    CHECK(rows(rows(v, "vertices")[0], "neighbours").size() == 100);
}

// What is refused: not a mesh or SubD, a hidden one, a bad index, a SubD part for a command that takes one at a time.
TEST(mesh29c_refusals)
{
    Session s;
    s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
    const dn::ObjectId id = s.last();
    const dn::ObjectId line = s.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    CHECK(dn::checkMeshSubDParts(s.doc, line, {0}, dn::PartKind::Face).find("not a mesh or a SubD") != std::string::npos);
    CHECK(dn::listMeshSubDParts(s.doc, *s.doc.find(line), dn::PartKind::Face).get("error"));
    CHECK(dn::checkMeshSubDParts(s.doc, id, {6}, dn::PartKind::Face).find("has no face 6: it has 6 faces (0-5)") != std::string::npos);
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {0}, dn::PartKind::Face, "toggle").why.find("mode is set, add or remove") != std::string::npos);
    s.line("InsertEdge");
    CHECK(dn::selectMeshSubDParts(s.doc, &s.run.prompt(), id, {0}, dn::PartKind::Edge, "set").why.find("one SubD edge at a time") != std::string::npos);
    CHECK(s.doc.subdParts().empty());
    s.run.input(dn::Input::escape());
    // add and remove
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {1, 2}, dn::PartKind::Vertex, "set").why.empty());
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {4}, dn::PartKind::Vertex, "add").why.empty());
    CHECK(dn::selectMeshSubDParts(s.doc, nullptr, id, {1}, dn::PartKind::Vertex, "remove").why.empty());
    CHECK((dn::pickedSubDIndices(s.doc, id, dn::PartKind::Vertex) == std::vector<int>{2, 4}));
}

// Commands that collect SubD edges (InsertEdgeloop and the like): part= adds the edge to their picks, as the window's
// click does, and Enter then works on it (29D found a plain click given headless is passed over).
TEST(mesh29c_subd_collecting_command_part)
{
    Session s;
    s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
    const dn::ObjectId id = s.last();
    s.line("InsertEdgeloop");
    CHECK(s.run.active() && s.run.prompt().selectObjects && (s.run.prompt().subdParts & dn::SubDPickEdges));
    CHECK(s.part(id, dn::PartKind::Edge, 0));
    CHECK(dn::pickedSubDIndices(s.doc, id, dn::PartKind::Edge) == std::vector<int>{0});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(intOf(s.list(id, dn::PartKind::Face).get("faces_total")) == 10);
}
