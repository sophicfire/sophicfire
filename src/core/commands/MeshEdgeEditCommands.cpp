// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshEdgeEditCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

#include "core/MeshEdgeEdit.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Mesh* meshOf(const Document& doc, ObjectId id)
{
    const Object* o = id ? doc.find(id) : nullptr;
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

// Where picks are found again in a mesh changed by the picks before them.
double findTolerance(const Document& doc) { return std::max(doc.absoluteTolerance() * 0.01, 1e-9); }

const ON_Color kPicked(31, 111, 235);

}  // namespace

double& MeshEdgeEditCommand::rememberedDistance()
{
    static double d = 0;
    return d;
}

const char* MeshEdgeEditCommand::name() const
{
    switch (m_kind) {
    case Kind::CollapseEdge: return "CollapseMeshEdge";
    case Kind::CollapseFace: return "CollapseMeshFace";
    case Kind::CollapseVertex: return "CollapseMeshVertex";
    case Kind::SplitEdge: return "SplitMeshEdge";
    case Kind::SwapEdge: return "SwapMeshEdge";
    case Kind::WeldEdge: return "WeldEdge";
    case Kind::UnweldEdge: return "UnweldEdge";
    case Kind::WeldVertices: return "WeldVertices";
    case Kind::UnweldVertex: return "UnweldVertex";
    }
    return "";
}

bool MeshEdgeEditCommand::wantsEdges() const
{
    return m_kind == Kind::CollapseEdge || m_kind == Kind::SplitEdge || m_kind == Kind::SwapEdge || m_kind == Kind::WeldEdge ||
           m_kind == Kind::UnweldEdge;
}

Prompt MeshEdgeEditCommand::prompt() const
{
    Prompt p;
    if (m_askDistance) {
        p.text = "Weld vertices within this distance of each other (0: the picked vertices become one) <" +
                 number(rememberedDistance()) + ">";
        return p;
    }
    if (m_onEdge) {
        p.text = "Point on the edge to split it at. Press Enter for its middle";
        p.constrainTo = ON_Line(m_edges.front().a, m_edges.front().b);
        return p;
    }
    switch (m_kind) {
    case Kind::CollapseEdge: p.text = "Select mesh edges to collapse. Press Enter when done"; break;
    case Kind::CollapseFace: p.text = "Select mesh faces to collapse. Press Enter when done"; break;
    case Kind::CollapseVertex: p.text = "Select mesh vertices to collapse. Press Enter when done"; break;
    case Kind::SplitEdge: p.text = "Select a mesh edge to split"; break;
    case Kind::SwapEdge: p.text = "Select mesh edges to swap. Press Enter when done"; break;
    case Kind::WeldEdge: p.text = "Select mesh edges to weld. Press Enter when done"; break;
    case Kind::UnweldEdge: p.text = "Select mesh edges to unweld. Press Enter when done"; break;
    case Kind::WeldVertices: p.text = "Select mesh vertices to weld. Press Enter when done"; break;
    case Kind::UnweldVertex: p.text = "Select mesh vertices to unweld. Press Enter when done"; break;
    }
    if (wantsEdges()) p.pickMeshEdges = true;
    else if (wantsFaces()) p.pickFaces = p.pickMeshFaces = true;
    else p.pickMeshVertices = true;
    if (m_kind == Kind::WeldVertices) p.options = {{"Distance", number(rememberedDistance())}};
    return p;
}

Step MeshEdgeEditCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont();
}

void MeshEdgeEditCommand::take(const Document& doc, ObjectId id, int part, bool toggle)
{
    const ON_Mesh* m = meshOf(doc, id);
    if (!m || part < 0) return;
    const double tol = findTolerance(doc);
    if (wantsEdges()) {
        if (part >= m->Topology().m_tope.Count()) return;
        const ON_Line l = meshEdgeLine(*m, part);
        auto it = std::find_if(m_edges.begin(), m_edges.end(), [&](const EdgePick& e) {
            return e.id == id && ((e.a.DistanceTo(l.from) <= tol && e.b.DistanceTo(l.to) <= tol) ||
                                  (e.a.DistanceTo(l.to) <= tol && e.b.DistanceTo(l.from) <= tol));
        });
        if (it == m_edges.end()) m_edges.push_back({id, l.from, l.to});
        else if (toggle) m_edges.erase(it);
    } else if (wantsFaces()) {
        if (part >= m->m_F.Count()) return;
        const std::vector<ON_3dPoint> c = meshFaceCorners(*m, part);
        auto it = std::find_if(m_faces.begin(), m_faces.end(), [&](const FacePick& f) {
            return f.id == id && f.corners.size() == c.size() && f.corners.front().DistanceTo(c.front()) <= tol &&
                   f.corners.back().DistanceTo(c.back()) <= tol;
        });
        if (it == m_faces.end()) m_faces.push_back({id, c});
        else if (toggle) m_faces.erase(it);
    } else {
        const ON_MeshTopology& top = m->Topology();
        if (part >= top.m_topv.Count()) return;
        const ON_3dPoint p = m->Vertex(top.m_topv[part].m_vi[0]);
        auto it = std::find_if(m_vertices.begin(), m_vertices.end(),
                               [&](const VertexPick& v) { return v.id == id && v.p.DistanceTo(p) <= tol; });
        if (it == m_vertices.end()) m_vertices.push_back({id, p});
        else if (toggle) m_vertices.erase(it);
    }
}

Step MeshEdgeEditCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askDistance) {
        if (in.kind == Input::Kind::Enter) {
            m_askDistance = false;
            return cont();
        }
        if (in.kind == Input::Kind::Text)
            if (const auto v = parseNumber(in.text)) {
                if (*v < 0) return cont("The distance cannot be negative.");
                rememberedDistance() = *v;
                m_askDistance = false;
                return cont();
            }
        return cont("Type a distance.");
    }
    if (m_onEdge) {
        if (in.kind == Input::Kind::Enter) return split(ctx, ON_3dPoint::UnsetPoint);
        if (in.kind == Input::Kind::Point) return split(ctx, in.point);
        return cont("Pick a point on the edge, or press Enter for its middle.");
    }
    if (in.kind == Input::Kind::Text) {
        if (m_kind == Kind::WeldVertices) {
            if (isOption(in.text, "Distance")) {
                m_askDistance = true;
                return cont();
            }
            if (const auto v = parseNumber(in.text)) {
                if (*v < 0) return cont("The distance cannot be negative.");
                rememberedDistance() = *v;
                return cont();
            }
        }
        return cont("Unknown input: \"" + in.text + "\"");
    }
    const bool click = in.kind == Input::Kind::Edge || in.kind == Input::Kind::Face;
    const bool box = in.kind == Input::Kind::Edges || in.kind == Input::Kind::Faces;
    if (click || box) {
        if (click && !meshOf(ctx.doc, in.object)) return cont(in.object ? "That is not a mesh." : std::string());
        const auto parts = click ? std::vector<std::pair<std::uint64_t, int>>{{in.object, in.part}} : in.parts;
        for (const auto& [id, part] : parts) take(ctx.doc, ObjectId(id), part, click);
        if (m_kind == Kind::SplitEdge && !m_edges.empty()) {
            m_edges.resize(1);
            m_onEdge = true;
        }
        return cont();
    }
    if (in.kind != Input::Kind::Enter) {
        const char* what = wantsEdges() ? "edges" : wantsFaces() ? "faces" : "vertices";
        return cont(std::string("Click mesh ") + what + " (or drag a box over them), then press Enter.");
    }
    if (m_edges.empty() && m_faces.empty() && m_vertices.empty()) return {Step::State::Cancelled, {}, {}};
    return run(ctx);
}

Step MeshEdgeEditCommand::split(CommandContext& ctx, const ON_3dPoint& at)
{
    const EdgePick e = m_edges.front();
    const ON_Mesh* m = meshOf(ctx.doc, e.id);
    if (!m) return {Step::State::Cancelled, {}, "The mesh is gone."};
    ON_Mesh mesh(*m);
    const int vBefore = mesh.Topology().m_topv.Count(), fBefore = mesh.m_F.Count();
    const int ei = findMeshEdge(mesh, e.a, e.b, findTolerance(ctx.doc));
    const MeshEditResult r = splitMeshEdge(mesh, ei, at);
    if (!r) return cont("Not split: " + r.why);
    const int vAfter = mesh.Topology().m_topv.Count(), fAfter = mesh.m_F.Count();
    ctx.doc.replace(e.id, mesh);
    return {Step::State::Done, {}, "Edge split. Vertices " + std::to_string(vBefore) + " -> " + std::to_string(vAfter) +
                                       ", faces " + std::to_string(fBefore) + " -> " + std::to_string(fAfter) + "."};
}

Step MeshEdgeEditCommand::run(CommandContext& ctx)
{
    const double tol = findTolerance(ctx.doc);
    std::map<ObjectId, ON_Mesh> meshes;
    long vBefore = 0, fBefore = 0;
    auto meshFor = [&](ObjectId id) -> ON_Mesh* {
        auto it = meshes.find(id);
        if (it != meshes.end()) return &it->second;
        const ON_Mesh* m = meshOf(ctx.doc, id);
        if (!m) return nullptr;
        ON_Mesh& made = meshes[id] = *m;
        vBefore += made.Topology().m_topv.Count();
        fBefore += made.m_F.Count();
        return &made;
    };
    long done = 0, refused = 0;
    std::string why;
    auto result = [&](const MeshEditResult& r) {
        if (r) ++done;
        else {
            ++refused;
            if (why.empty()) why = r.why;
        }
    };
    if (wantsEdges()) {
        for (const EdgePick& e : m_edges) {
            ON_Mesh* m = meshFor(e.id);
            if (!m) continue;
            const int ei = findMeshEdge(*m, e.a, e.b, tol);
            if (ei < 0) {
                result({false, "The edge is gone: an edit before it changed its end."});
                continue;
            }
            switch (m_kind) {
            case Kind::CollapseEdge: result(collapseMeshEdge(*m, ei)); break;
            case Kind::SwapEdge: result(swapMeshEdge(*m, ei)); break;
            case Kind::WeldEdge: result(weldMeshEdge(*m, ei)); break;
            case Kind::UnweldEdge: result(unweldMeshEdge(*m, ei)); break;
            default: break;
            }
        }
    } else if (wantsFaces()) {
        for (const FacePick& f : m_faces) {
            ON_Mesh* m = meshFor(f.id);
            if (!m) continue;
            const int fi = findMeshFace(*m, f.corners, tol);
            if (fi < 0) result({false, "The face is gone: an edit before it changed it."});
            else result(collapseMeshFace(*m, fi));
        }
    } else if (m_kind == Kind::WeldVertices) {
        std::map<ObjectId, std::vector<ON_3dPoint>> byMesh;
        for (const VertexPick& v : m_vertices) byMesh[v.id].push_back(v.p);
        for (const auto& [id, pts] : byMesh) {
            ON_Mesh* m = meshFor(id);
            if (!m) continue;
            std::vector<int> places;
            for (const ON_3dPoint& p : pts)
                if (const int tv = findMeshVertex(*m, p, tol); tv >= 0) places.push_back(tv);
            if (rememberedDistance() > 0) {
                int groups = 0;
                const MeshEditResult r = weldMeshVerticesWithin(*m, places, rememberedDistance(), &groups);
                done += groups;
                if (!r) result(r);
                else if (!r.why.empty()) ++refused, why = why.empty() ? r.why : why;
            } else {
                result(weldMeshVertices(*m, places));
            }
        }
    } else {
        for (const VertexPick& v : m_vertices) {
            ON_Mesh* m = meshFor(v.id);
            if (!m) continue;
            const int tv = findMeshVertex(*m, v.p, tol);
            if (tv < 0) {
                result({false, "The vertex is gone: an edit before it moved it."});
                continue;
            }
            result(m_kind == Kind::CollapseVertex ? collapseMeshVertex(*m, tv) : unweldMeshVertex(*m, tv));
        }
    }
    long vAfter = 0, fAfter = 0;
    for (auto& [id, m] : meshes) {
        vAfter += m.Topology().m_topv.Count();
        fAfter += m.m_F.Count();
    }
    const char* verb = "";
    const char *one = "edge", *many = "edges";
    switch (m_kind) {
    case Kind::CollapseEdge: verb = "collapsed"; break;
    case Kind::CollapseFace: verb = "collapsed", one = "face", many = "faces"; break;
    case Kind::CollapseVertex: verb = "collapsed", one = "vertex", many = "vertices"; break;
    case Kind::SwapEdge: verb = "swapped"; break;
    case Kind::WeldEdge: verb = "welded"; break;
    case Kind::UnweldEdge: verb = "unwelded"; break;
    case Kind::WeldVertices: verb = "welded", one = "group of vertices", many = "groups of vertices"; break;
    case Kind::UnweldVertex: verb = "unwelded", one = "vertex", many = "vertices"; break;
    case Kind::SplitEdge: break;
    }
    if (!done) {
        std::string msg = std::string("Nothing ") + verb + ".";
        if (!why.empty()) msg += " " + why;
        return {Step::State::Cancelled, {}, msg};
    }
    for (auto& [id, m] : meshes) ctx.doc.replace(id, m);
    std::string msg = count(done, one, many) + " " + verb + ". Vertices " + std::to_string(vBefore) + " -> " +
                      std::to_string(vAfter) + ", faces " + std::to_string(fBefore) + " -> " + std::to_string(fAfter) + ".";
    if (refused) msg += " " + std::to_string(refused) + " not " + verb + ": " + why;
    return {Step::State::Done, {}, msg};
}

Preview MeshEdgeEditCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    PreviewMarks marks;
    marks.color = kPicked;
    for (const EdgePick& e : m_edges) marks.curves.push_back(std::make_shared<ON_LineCurve>(e.a, e.b));
    for (const FacePick& f : m_faces) {
        ON_Polyline pl;
        for (const ON_3dPoint& p : f.corners) pl.Append(p);
        pl.Append(f.corners.front());
        marks.curves.push_back(std::make_shared<ON_PolylineCurve>(pl));
    }
    for (const VertexPick& v : m_vertices) marks.dots.push_back(v.p);
    if (m_onEdge && cursor.IsValid()) {
        const ON_Line l(m_edges.front().a, m_edges.front().b);
        double t = 0.5;
        l.ClosestPointTo(cursor, &t);
        pv.markers.push_back(l.PointAt(std::clamp(t, 0.0, 1.0)));
    }
    if (!marks.curves.empty() || !marks.dots.empty()) pv.marks.push_back(std::move(marks));
    return pv;
}

}  // namespace dn

DN_COMMAND("CollapseMeshEdge", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::CollapseEdge))
DN_COMMAND("CollapseMeshFace", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::CollapseFace))
DN_COMMAND("CollapseMeshVertex", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::CollapseVertex))
DN_COMMAND("SplitMeshEdge", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::SplitEdge))
DN_COMMAND("SwapMeshEdge", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::SwapEdge))
DN_COMMAND("WeldEdge", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::WeldEdge))
DN_COMMAND("UnweldEdge", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::UnweldEdge))
DN_COMMAND("WeldVertices", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::WeldVertices))
DN_COMMAND("UnweldVertex", dn::MeshEdgeEditCommand(dn::MeshEdgeEditCommand::Kind::UnweldVertex))
