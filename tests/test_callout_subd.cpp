// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CALL-SUBD (docs/commands/callout.md, 2026-12-06): callouts on SubD and mesh objects. A SubD's faces, edges and
// vertices are kept by their lasting names (face@12 ...) and found again after a vertex move and after their indices
// moved; a mesh's by where they were (centre, normal) after its faces were renumbered; the Callout command takes the
// picks a viewport gives for them (a SubD part's component id, a mesh face's index, a point near a corner); the JSON
// keeps the names; the AI-facing list names them; MCP part= gives them to the waiting command.
#include <cmath>
#include <string>

#include "core/Callouts.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/SubD.h"
#include "testing.h"

namespace {

// A closed box mesh of quads, x0..x1 by y0..y1 by z0..z1.
ON_Mesh boxMesh(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Mesh m;
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    for (const auto& p : c) m.SetVertex(m.VertexCount(), p);
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& q : f) m.SetQuad(m.FaceCount(), q[0], q[1], q[2], q[3]);
    m.ComputeVertexNormals();
    return m;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    dn::ObjectId subdBox()
    {
        const ON_Mesh m = boxMesh(0, 0, 0, 10, 10, 10);
        auto s = dn::subdFromMesh(m, false);
        return s ? doc.add(*s) : 0;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
};

// The SubD face (index as list_faces numbers them) whose control net centre is nearest `p`.
int subdFaceNear(const ON_SubD& s, const ON_3dPoint& p)
{
    const dn::SubDNumbering n = dn::subdNumbering(s);
    int best = -1;
    double d = 1e300;
    for (int i = 0; i < n.count(dn::PartKind::Face); ++i)
        if (const double e = dn::meshSubDPartPoint(s, dn::PartKind::Face, i).DistanceTo(p); e < d) d = e, best = i;
    return best;
}

}  // namespace

TEST(callsubd_command_takes_subd_faces_by_lasting_name)
{
    Session s;
    const dn::ObjectId id = s.subdBox();
    CHECK(id != 0);
    const ON_SubD* sd = s.subd(id);
    CHECK(sd != nullptr);
    if (!sd) return;
    const dn::SubDNumbering n = dn::subdNumbering(*sd);
    const int top = subdFaceNear(*sd, ON_3dPoint(5, 5, 10)), side = subdFaceNear(*sd, ON_3dPoint(10, 5, 5));
    CHECK(top >= 0 && side >= 0 && top != side);
    const unsigned topId = n.idOf(dn::PartKind::Face, top), sideId = n.idOf(dn::PartKind::Face, side);

    // The prompt takes SubD and mesh parts (the window's faceUnder hits them only then).
    s.run.typed("Callout");
    s.run.typed("Scope=Face");
    CHECK(s.run.active() && s.run.prompt().faceUnderCursor && s.run.prompt().subdMeshParts);
    // A click gives the SubD face's component id (as the window does); Shift+click adds another.
    s.run.input(dn::Input::pickedFace(id, int(topId), ON_3dPoint(5, 5, 9)));
    CHECK(s.run.active() && s.run.prompt().text.rfind("More parts", 0) == 0);
    // The preview outlines the face taken.
    const dn::Preview pv = s.run.preview(ON_3dPoint(5, 5, 9));
    CHECK(!pv.marks.empty() && !pv.marks.front().curves.empty());
    s.run.input(dn::Input::pickedFace(id, int(sideId), ON_3dPoint(9, 5, 5)));
    s.run.input(dn::Input::enter());
    s.run.typed("round this");
    CHECK(!s.run.active());
    CHECK(s.doc.callouts().items.size() == 1);
    if (s.doc.callouts().items.size() != 1) return;
    const dn::Callout c = s.doc.callouts().items[0];
    CHECK(c.scope == dn::CalloutScope::Faces && c.object == id && c.parts.size() == 2);
    CHECK(c.parts[0].index == top && c.parts[0].name == "face@" + std::to_string(topId));
    CHECK(c.parts[1].name == "face@" + std::to_string(sideId));
    const dn::ResolvedScope r = dn::resolveScope(s.doc, c);
    CHECK(r.missing.empty() && r.indices.size() == 2 && r.names.size() == 2 && !r.moved);
    CHECK(r.names.size() == 2 && r.names[0] == c.parts[0].name);

    // The highlight: the face's patch of the smooth surface as triangles.
    dn::CalloutPartShape shape;
    dn::calloutPartShape(s.doc, id, dn::CalloutScope::Faces, top, shape);
    CHECK(!shape.triangles.empty() && !shape.lines.empty());
    CHECK(dn::calloutPartLabel(s.doc, id, dn::CalloutScope::Faces, top) == c.parts[0].name);

    // The AI reads the names.
    const dn::json::Value info = dn::calloutInfo(s.doc, c);
    const dn::json::Value* scope = info.get("scope");
    CHECK(scope && scope->get("names") && scope->get("names")->items.size() == 2);
    CHECK(scope && scope->str("object_kind") == "subd");

    // The JSON keeps the names.
    const dn::CalloutSet back = dn::calloutsFromText(dn::calloutsText(s.doc.callouts()), &s.doc);
    CHECK(back.items.size() == 1 && back.items[0].parts.size() == 2 && back.items[0].parts[1].name == c.parts[1].name);

    // A control point moved: the faces are the same ones (by name).
    {
        ON_SubD moved(*sd);
        ON_SubDVertexIterator vit(moved);
        for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex())
            if (v->ControlNetPoint().z > 9 && v->ControlNetPoint().x > 9 && v->ControlNetPoint().y > 9)
                const_cast<ON_SubDVertex*>(v)->SetControlNetPoint(v->ControlNetPoint() + ON_3dVector(0, 0, 4), true);
        moved.ClearEvaluationCache();
        CHECK(s.doc.replace(id, moved));
        const dn::ResolvedScope r2 = dn::resolveScope(s.doc, s.doc.callouts().items[0]);
        CHECK(r2.missing.empty() && r2.indices.size() == 2 && r2.names == r.names && !r2.moved);
    }
    // An index stored wrong (the faces renumbered by an edit): found again by its name, said moved.
    {
        dn::Callout odd = s.doc.callouts().items[0];
        odd.parts[0].index = (odd.parts[0].index + 1) % 6;
        const dn::ResolvedScope r3 = dn::resolveScope(s.doc, odd);
        CHECK(r3.moved && !r3.indices.empty() && r3.indices[0] == top);
    }
    // A name the SubD no longer has: said missing.
    {
        dn::Callout gone = s.doc.callouts().items[0];
        gone.parts[0].name = "face@99999";
        const dn::ResolvedScope r4 = dn::resolveScope(s.doc, gone);
        CHECK(r4.missing.size() == 1 && r4.indices.size() == 1);
    }
}

TEST(callsubd_command_takes_subd_edges_and_vertices)
{
    Session s;
    const dn::ObjectId id = s.subdBox();
    const ON_SubD* sd = s.subd(id);
    CHECK(sd != nullptr);
    if (!sd) return;
    const dn::SubDNumbering n = dn::subdNumbering(*sd);
    const int edges = n.count(dn::PartKind::Edge);
    CHECK(edges == 12);
    const unsigned edgeId = n.idOf(dn::PartKind::Edge, 3);
    s.run.typed("Callout");
    s.run.typed("Scope=Edge");
    CHECK(s.run.prompt().pickEdges && s.run.prompt().subdMeshParts);
    s.run.input(dn::Input::pickedEdge(id, int(edgeId), dn::meshSubDPartPoint(*sd, dn::PartKind::Edge, 3)));
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());  // no text
    CHECK(s.doc.callouts().items.size() == 1);
    if (s.doc.callouts().items.empty()) return;
    {
        const dn::Callout& c = s.doc.callouts().items[0];
        CHECK(c.scope == dn::CalloutScope::Edges && c.parts.size() == 1 && c.parts[0].index == 3);
        CHECK(c.parts[0].name == "edge@" + std::to_string(edgeId));
        dn::CalloutPartShape shape;
        dn::calloutPartShape(s.doc, id, dn::CalloutScope::Edges, 3, shape);
        CHECK(!shape.lines.empty());
    }
    // Vertex: a click on a face near a corner takes the corner nearest (where it shows: the limit point).
    s.run.typed("Callout");
    s.run.typed("Scope=Vertex");
    CHECK(s.run.prompt().faceUnderCursor && s.run.prompt().subdMeshParts);
    const int face = subdFaceNear(*sd, ON_3dPoint(5, 5, 10));
    s.run.input(dn::Input::pickedFace(id, int(n.idOf(dn::PartKind::Face, face)), ON_3dPoint(9.5, 9.5, 9.5)));
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    CHECK(s.doc.callouts().items.size() == 2);
    if (s.doc.callouts().items.size() != 2) return;
    const dn::Callout& v = s.doc.callouts().items[1];
    CHECK(v.scope == dn::CalloutScope::Vertices && v.parts.size() == 1);
    if (v.parts.size() == 1) {
        const ON_3dPoint corner = dn::meshSubDPartPoint(*sd, dn::PartKind::Vertex, v.parts[0].index);
        CHECK(corner.DistanceTo(ON_3dPoint(10, 10, 10)) < 1e-6);
        CHECK(v.parts[0].name.rfind("vertex@", 0) == 0);
    }
    // MCP part={"id", "vertex": i} while Scope=Vertex waits: that very vertex.
    s.run.typed("Callout");
    s.run.typed("Scope=Vertex");
    const dn::PartGiven g = dn::meshSubDPartInput(s.doc, s.run.prompt(), id, dn::PartKind::Vertex, 0);
    CHECK(g.why.empty() && g.input);
    if (g.input) s.run.input(*g.input);
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    CHECK(s.doc.callouts().items.size() == 3);
    if (s.doc.callouts().items.size() == 3) CHECK(s.doc.callouts().items[2].parts.size() == 1 && s.doc.callouts().items[2].parts[0].index == 0);
    // Object scope on a SubD.
    s.run.typed("Callout");
    s.run.typed("Scope=Object");
    s.run.input(dn::Input::pickedFace(id, int(n.idOf(dn::PartKind::Face, face)), ON_3dPoint(5, 5, 10)));
    s.run.input(dn::Input::enter());
    CHECK(s.doc.callouts().items.size() == 4);
    if (s.doc.callouts().items.size() == 4) CHECK(s.doc.callouts().items[3].scope == dn::CalloutScope::Object && s.doc.callouts().items[3].object == id);
}

TEST(callsubd_mesh_faces_found_again_after_renumbering)
{
    Session s;
    const ON_Mesh m = boxMesh(0, 0, 0, 10, 10, 10);
    const dn::ObjectId id = s.doc.add(m);
    // Top face is face 1 (z = 10).
    s.run.typed("Callout");
    s.run.typed("Scope=Face");
    s.run.input(dn::Input::pickedFace(id, 1, ON_3dPoint(5, 5, 10)));
    s.run.input(dn::Input::enter());
    s.run.typed("mesh top");
    CHECK(s.doc.callouts().items.size() == 1);
    if (s.doc.callouts().items.empty()) return;
    const dn::Callout c = s.doc.callouts().items[0];
    CHECK(c.parts.size() == 1 && c.parts[0].index == 1 && !c.parts[0].where.isNull());
    CHECK(c.parts[0].says.find("mesh face 1") != std::string::npos);
    {
        dn::CalloutPartShape shape;
        dn::calloutPartShape(s.doc, id, dn::CalloutScope::Faces, 1, shape);
        CHECK(shape.triangles.size() == 2);
    }
    // The faces renumbered (reversed order): the top is found again by where it was.
    ON_Mesh r;
    for (int i = 0; i < m.VertexCount(); ++i) r.SetVertex(i, ON_3dPoint(m.m_V[i]));
    for (int f = m.FaceCount() - 1; f >= 0; --f) r.SetQuad(r.FaceCount(), m.m_F[f].vi[0], m.m_F[f].vi[1], m.m_F[f].vi[2], m.m_F[f].vi[3]);
    CHECK(s.doc.replace(id, r));
    const dn::ResolvedScope rs = dn::resolveScope(s.doc, s.doc.callouts().items[0]);
    CHECK(rs.missing.empty() && rs.indices.size() == 1 && rs.moved);
    if (!rs.indices.empty()) CHECK(rs.indices[0] == 4);
    // Moved far (the whole mesh lifted 30): no longer there, said so.
    const ON_Mesh lifted = boxMesh(0, 0, 30, 10, 10, 40);
    CHECK(s.doc.replace(id, lifted));
    const dn::ResolvedScope gone = dn::resolveScope(s.doc, s.doc.callouts().items[0]);
    CHECK(gone.missing.size() == 1);

    // Edges (topology) and vertices (topology, nearest the click).
    CHECK(s.doc.replace(id, m));
    s.run.typed("Callout");
    s.run.typed("Scope=Edge");
    s.run.input(dn::Input::pickedEdge(id, 2, dn::calloutPartPoint(s.doc, id, dn::CalloutScope::Edges, 2)));
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    s.run.typed("Callout");
    s.run.typed("Scope=Vertex");
    s.run.input(dn::Input::pickedFace(id, 1, ON_3dPoint(9, 9, 10)));
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    CHECK(s.doc.callouts().items.size() == 3);
    if (s.doc.callouts().items.size() == 3) {
        const dn::Callout& e = s.doc.callouts().items[1];
        CHECK(e.scope == dn::CalloutScope::Edges && e.parts.size() == 1 && e.parts[0].index == 2);
        const dn::ResolvedScope er = dn::resolveScope(s.doc, e);
        CHECK(er.indices.size() == 1 && er.missing.empty());
        const dn::Callout& v = s.doc.callouts().items[2];
        CHECK(v.parts.size() == 1);
        if (v.parts.size() == 1) CHECK(dn::calloutPartPoint(s.doc, id, dn::CalloutScope::Vertices, v.parts[0].index).DistanceTo(ON_3dPoint(10, 10, 10)) < 1e-9);
        const dn::json::Value info = dn::calloutInfo(s.doc, v);
        CHECK(info.get("scope") && info.get("scope")->str("object_kind") == "mesh");
    }
}

TEST(callsubd_mcp_gives_subd_and_mesh_faces_to_callout)
{
    Session s;
    const dn::ObjectId sid = s.subdBox();
    const dn::ObjectId mid = s.doc.add(boxMesh(20, 0, 0, 30, 10, 10));
    s.run.typed("Callout");
    s.run.typed("Scope=Face");  // remembered from an earlier run otherwise
    // A SubD face by index (send_input part={"id", "face": 2}): given as a click would give it.
    dn::PartGiven g = dn::meshSubDPartInput(s.doc, s.run.prompt(), sid, dn::PartKind::Face, 2);
    CHECK(g.why.empty() && g.input && g.input->kind == dn::Input::Kind::Face);
    if (g.input) s.run.input(*g.input);
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    CHECK(s.doc.callouts().items.size() == 1);
    if (!s.doc.callouts().items.empty()) CHECK(s.doc.callouts().items[0].parts.size() == 1 && s.doc.callouts().items[0].parts[0].index == 2);
    // A mesh face.
    s.run.typed("Callout");
    s.run.typed("Scope=Face");
    g = dn::meshSubDPartInput(s.doc, s.run.prompt(), mid, dn::PartKind::Face, 3);
    CHECK(g.why.empty() && g.input);
    if (g.input) s.run.input(*g.input);
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    CHECK(s.doc.callouts().items.size() == 2);
    if (s.doc.callouts().items.size() == 2) CHECK(s.doc.callouts().items[1].object == mid && s.doc.callouts().items[1].parts[0].index == 3);
    // Not a command taking SubD parts: still refused (another prompt).
    s.run.input(dn::Input::escape());
    dn::Prompt plain;
    plain.faceUnderCursor = true;
    CHECK(!dn::meshSubDPartInput(s.doc, plain, sid, dn::PartKind::Face, 2).why.empty());
}
