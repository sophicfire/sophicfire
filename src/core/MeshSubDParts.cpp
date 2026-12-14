// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// A mesh's and a SubD's faces, edges and vertices by index (batch 29C, docs/commands/mcp_ai_round3.md). See MeshSubDParts.h.
#include "core/MeshSubDParts.h"
#include "core/PartNames.h"  // card 60A

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

#include "core/MeshExtract.h"
#include "core/SubDPicking.h"

namespace dn {

const char* partWord(PartKind k) { return k == PartKind::Face ? "face" : k == PartKind::Edge ? "edge" : "vertex"; }
const char* partsWord(PartKind k) { return k == PartKind::Face ? "faces" : k == PartKind::Edge ? "edges" : "vertices"; }
int subdKindOf(PartKind k) { return k == PartKind::Face ? SubDPartFace : k == PartKind::Edge ? SubDPartEdge : SubDPartVertex; }

bool hasMeshSubDParts(const ON_Geometry& g) { return ON_Mesh::Cast(&g) || ON_SubD::Cast(&g); }

// ---- SubD numbering ------------------------------------------------------------------------------------------------

int SubDNumbering::edgeIndex(int a, int b) const
{
    const auto key = SubDNet::key(a, b);
    const auto it = std::lower_bound(edges.begin(), edges.end(), key);
    return it != edges.end() && *it == key ? int(it - edges.begin()) : -1;
}

int SubDNumbering::indexOf(const SubDPart& part) const
{
    auto find = [](const std::vector<unsigned>& ids, unsigned id) {
        const auto it = std::lower_bound(ids.begin(), ids.end(), id);
        return it != ids.end() && *it == id ? int(it - ids.begin()) : -1;
    };
    if (part.kind == SubDPartVertex) return find(vertexIds, part.comp);
    if (part.kind == SubDPartFace) return find(faceIds, part.comp);
    for (size_t i = 0; i < edgeIds.size(); ++i)
        if (edgeIds[i] == part.comp) return int(i);
    return -1;
}

unsigned SubDNumbering::idOf(PartKind k, int index) const
{
    const auto& ids = k == PartKind::Vertex ? vertexIds : k == PartKind::Face ? faceIds : edgeIds;
    return index >= 0 && index < int(ids.size()) ? ids[size_t(index)] : 0;
}

int SubDNumbering::count(PartKind k) const
{
    return k == PartKind::Vertex ? int(net.pts.size()) : k == PartKind::Face ? int(net.faces.size()) : int(edges.size());
}

SubDNumbering subdNumbering(const ON_SubD& s)
{
    SubDNumbering n;
    n.net = subdNet(s);
    const SubDIndex ids = subdIndex(s);
    n.vertexIds = ids.vertexIds;
    n.faceIds = ids.faceIds;
    for (const auto& [e, uses] : n.net.edges()) n.edges.push_back(e);  // sorted by their two points
    n.edgeIds.assign(n.edges.size(), 0);
    for (const auto& [id, ab] : ids.edges)
        if (ab.first >= 0 && ab.second >= 0)
            if (const int i = n.edgeIndex(ab.first, ab.second); i >= 0) n.edgeIds[size_t(i)] = id;
    return n;
}

int meshSubDPartCount(const ON_Geometry& g, PartKind k)
{
    if (const auto* m = ON_Mesh::Cast(&g)) {
        if (k == PartKind::Face) return m->FaceCount();
        const ON_MeshTopology& top = m->Topology();
        return k == PartKind::Edge ? top.m_tope.Count() : top.m_topv.Count();
    }
    if (const auto* s = ON_SubD::Cast(&g)) return subdNumbering(*s).count(k);
    return 0;
}

namespace {

// A mesh's or SubD's parts, numbered as the header says, with what joins them.
struct Parts {
    bool subd = false;
    std::vector<ON_3dPoint> pts;               // by vertex
    std::vector<std::vector<int>> faces;       // corners (vertex indices) by face
    std::vector<std::pair<int, int>> edges;    // ends by edge
    std::vector<std::vector<int>> faceEdges;   // by face
    std::vector<std::vector<int>> edgeFaces;   // by edge
    std::vector<std::vector<int>> vertexEdges;
    std::vector<std::vector<int>> vertexFaces;
    std::vector<char> creased;                 // by edge (a SubD's crease between two faces)
    std::vector<char> corner;                  // by vertex (a SubD's corner tag)
    std::vector<ON_3dVector> faceNormal;
    std::vector<ON_3dPoint> faceCentre;

    int count(PartKind k) const
    {
        return k == PartKind::Face ? int(faces.size()) : k == PartKind::Edge ? int(edges.size()) : int(pts.size());
    }
    ON_3dPoint centre(PartKind k, int i) const
    {
        if (k == PartKind::Face) return faceCentre[size_t(i)];
        if (k == PartKind::Edge) return (pts[size_t(edges[size_t(i)].first)] + pts[size_t(edges[size_t(i)].second)]) / 2;
        return pts[size_t(i)];
    }
    ON_3dVector normal(PartKind k, int i) const
    {
        if (k == PartKind::Face) return faceNormal[size_t(i)];
        ON_3dVector n(0, 0, 0);
        for (int f : k == PartKind::Edge ? edgeFaces[size_t(i)] : vertexFaces[size_t(i)]) n += faceNormal[size_t(f)];
        n.Unitize();
        return n;
    }
};

ON_3dVector newell(const std::vector<ON_3dPoint>& pts, const std::vector<int>& F)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < F.size(); ++i) {
        const ON_3dPoint& a = pts[size_t(F[i])];
        const ON_3dPoint& b = pts[size_t(F[(i + 1) % F.size()])];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}

void finish(Parts& p)
{
    p.vertexEdges.assign(p.pts.size(), {});
    p.vertexFaces.assign(p.pts.size(), {});
    for (size_t e = 0; e < p.edges.size(); ++e) {
        p.vertexEdges[size_t(p.edges[e].first)].push_back(int(e));
        p.vertexEdges[size_t(p.edges[e].second)].push_back(int(e));
    }
    for (size_t f = 0; f < p.faces.size(); ++f) {
        const auto& F = p.faces[f];
        std::set<int> once(F.begin(), F.end());
        for (int v : once) p.vertexFaces[size_t(v)].push_back(int(f));
        ON_3dPoint c(0, 0, 0);
        for (int v : once) c += p.pts[size_t(v)];
        p.faceCentre.push_back(once.empty() ? c : c / double(once.size()));
        p.faceNormal.push_back(newell(p.pts, F));
    }
    p.creased.resize(p.edges.size(), 0);
    p.corner.resize(p.pts.size(), 0);
}

Parts meshParts(const ON_Mesh& m)
{
    Parts p;
    const ON_MeshTopology& top = m.Topology();
    for (int i = 0; i < top.m_topv.Count(); ++i) {
        const ON_MeshTopologyVertex& v = top.m_topv[i];
        p.pts.push_back(v.m_v_count > 0 ? ON_3dPoint(m.Vertex(v.m_vi[0])) : ON_3dPoint::Origin);
    }
    for (int i = 0; i < top.m_tope.Count(); ++i) {
        const ON_MeshTopologyEdge& e = top.m_tope[i];
        p.edges.push_back({e.m_topvi[0], e.m_topvi[1]});
        std::vector<int> fs(e.m_topfi, e.m_topfi + e.m_topf_count);
        p.edgeFaces.push_back(std::move(fs));
    }
    for (int fi = 0; fi < m.m_F.Count(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        std::vector<int> F;
        const int corners = f.IsTriangle() ? 3 : 4;
        for (int k = 0; k < corners; ++k) F.push_back(top.m_topv_map[f.vi[k]]);
        p.faces.push_back(std::move(F));
        std::vector<int> E;
        if (fi < top.m_topf.Count()) {
            const ON_MeshTopologyFace& tf = top.m_topf[fi];
            for (int k = 0; k < corners; ++k) E.push_back(tf.m_topei[k]);
        }
        p.faceEdges.push_back(std::move(E));
    }
    finish(p);
    return p;
}

Parts partsOfSubD(const SubDNumbering& n)
{
    Parts p;
    p.subd = true;
    p.pts = n.net.pts;
    p.faces = n.net.faces;
    p.edges = n.edges;
    p.edgeFaces.assign(p.edges.size(), {});
    for (size_t f = 0; f < p.faces.size(); ++f) {
        const auto& F = p.faces[f];
        std::vector<int> E;
        for (size_t i = 0; i < F.size(); ++i) {
            const int e = n.edgeIndex(F[i], F[(i + 1) % F.size()]);
            E.push_back(e);
            if (e >= 0) p.edgeFaces[size_t(e)].push_back(int(f));
        }
        p.faceEdges.push_back(std::move(E));
    }
    finish(p);
    for (size_t e = 0; e < p.edges.size(); ++e) p.creased[e] = n.net.creases.count(p.edges[e]) != 0;
    for (int v : n.net.corners)
        if (v >= 0 && v < int(p.corner.size())) p.corner[size_t(v)] = 1;
    return p;
}

std::optional<Parts> partsOf(const ON_Geometry& g)
{
    if (const auto* m = ON_Mesh::Cast(&g)) return meshParts(*m);
    if (const auto* s = ON_SubD::Cast(&g)) return partsOfSubD(subdNumbering(*s));
    return std::nullopt;
}

Info ints(const std::vector<int>& v)
{
    std::vector<Info> out;
    out.reserve(v.size());
    for (int i : v) out.push_back(Info::of(i));
    return Info::listOf(std::move(out));
}

std::vector<int> sortedOnce(std::vector<int> v)
{
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

Info row(const Parts& p, PartKind k, int i)
{
    Info r = Info::mapOf();
    r.set("index", Info::of(i));
    if (k == PartKind::Face) {
        r.set("centre", Info::of(p.faceCentre[size_t(i)]));
        r.set("normal", Info::of(p.faceNormal[size_t(i)]));
        r.set("corners", ints(p.faces[size_t(i)]));
        r.set("edges", ints(p.faceEdges[size_t(i)]));
        std::vector<int> next;
        for (int e : p.faceEdges[size_t(i)])
            if (e >= 0)
                for (int f : p.edgeFaces[size_t(e)])
                    if (f != i) next.push_back(f);
        r.set("neighbours", ints(sortedOnce(std::move(next))));
    } else if (k == PartKind::Edge) {
        const auto [a, b] = p.edges[size_t(i)];
        r.set("start", Info::of(p.pts[size_t(a)]));
        r.set("end", Info::of(p.pts[size_t(b)]));
        r.set("centre", Info::of(p.centre(k, i)));
        r.set("length", Info::of(p.pts[size_t(a)].DistanceTo(p.pts[size_t(b)])));
        r.set("vertices", ints({a, b}));
        r.set("faces", ints(p.edgeFaces[size_t(i)]));
        r.set("open", Info::of(p.edgeFaces[size_t(i)].size() == 1));
        if (p.subd) r.set("creased", Info::of(bool(p.creased[size_t(i)])));
    } else {
        r.set("point", Info::of(p.pts[size_t(i)]));
        r.set("normal", Info::of(p.normal(k, i)));
        std::vector<int> next;
        for (int e : p.vertexEdges[size_t(i)]) next.push_back(p.edges[size_t(e)].first == i ? p.edges[size_t(e)].second : p.edges[size_t(e)].first);
        r.set("neighbours", ints(sortedOnce(std::move(next))));
        r.set("faces", ints(p.vertexFaces[size_t(i)]));
        if (p.subd) r.set("corner", Info::of(bool(p.corner[size_t(i)])));
    }
    return r;
}

std::string text(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

}  // namespace

Info listMeshSubDParts(const Document& doc, const Object& o, PartKind k, int from, int limit, const PartsFilter& filter)
{
    Info r = Info::mapOf();
    r.set("id", Info::of(double(o.id)));
    const auto parts = partsOf(*o.geometry);
    if (!parts) {
        r.set("error", Info::of(std::string("Faces, edges and vertices are listed by index here for meshes and SubD (this object is a ") +
                                o.geometry->ClassId()->ClassName() + ")."));
        return r;
    }
    const Parts& p = *parts;
    const int total = p.count(k);
    // The parts the filter leaves, in the order listed.
    std::vector<int> listed;
    std::vector<double> distance(size_t(total), 0);
    std::optional<ON_3dVector> dir = filter.normal;
    if (dir && !dir->Unitize()) {
        r.set("error", Info::of("normal is a direction: [x, y, z], not all 0 (e.g. [0, 0, 1] for faces facing up)."));
        return r;
    }
    const double angle = std::clamp(filter.angle, 0.0, 180.0);
    const double cosMin = std::cos(angle * ON_PI / 180) - 1e-9;
    std::vector<char> allowed;  // card 34C: where=
    if (filter.only) {
        allowed.assign(size_t(total), 0);
        for (int i : *filter.only)
            if (i >= 0 && i < total) allowed[size_t(i)] = 1;
    }
    for (int i = 0; i < total; ++i) {
        if (!allowed.empty() && !allowed[size_t(i)]) continue;
        if (dir && !(p.normal(k, i) * *dir >= cosMin)) continue;
        listed.push_back(i);
    }
    const int matched = int(listed.size());
    if (filter.near) {
        for (int i : listed) distance[size_t(i)] = p.centre(k, i).DistanceTo(*filter.near);
        std::stable_sort(listed.begin(), listed.end(), [&](int a, int b) { return distance[size_t(a)] < distance[size_t(b)]; });
        listed.resize(std::min(listed.size(), size_t(std::clamp(filter.count, 1, kMaxRows))));
    }
    const int shown = int(listed.size());
    from = std::clamp(from, 0, shown);
    limit = std::clamp(limit, 1, kMaxRows);
    const int to = std::min(shown, from + limit);
    std::vector<Info> rows;
    // Card 60A (core/PartNames.h): a SubD's parts are named by their component ids, which its edits keep.
    std::optional<SubDNumbering> ids;
    if (p.subd) ids = subdNumbering(*ON_SubD::Cast(o.geometry.get()));
    for (int j = from; j < to; ++j) {
        Info one = row(p, k, listed[size_t(j)]);
        if (ids)
            if (const unsigned cid = ids->idOf(k, listed[size_t(j)]))
                one.set("name", Info::of(subdPartName(k == PartKind::Vertex ? 0 : k == PartKind::Edge ? 1 : 2, cid)));
        if (filter.near) one.set("distance", Info::of(distance[size_t(listed[size_t(j)])]));
        // Card 34C: a face's group (its name_object name).
        if (k == PartKind::Face)
            if (const auto it = o.faceLabels.find(listed[size_t(j)]); it != o.faceLabels.end() && !it->second.name.empty())
                one.set("group", Info::of(it->second.name));
        rows.push_back(std::move(one));
    }
    const std::string word = partsWord(k);
    r.set("kind", Info::of(p.subd ? "SubD" : "Mesh"));
    r.set(word + "_total", Info::of(total));
    if (filter.near || dir || filter.only) {
        std::string how;
        if (filter.only) how = "the condition given (where): " + std::to_string(int(filter.only->size())) + " of " + std::to_string(total);
        if (dir) how += std::string(how.empty() ? "" : "; ") + "facing within " + text(angle) + " degrees of the normal given (" + std::to_string(matched) + " of " + std::to_string(total) + ")";
        if (filter.near) how += std::string(how.empty() ? "" : "; ") + "nearest the point first, at most " + std::to_string(std::clamp(filter.count, 1, kMaxRows));
        r.set("filter", Info::of(how));
        r.set("matched", Info::of(shown));
    }
    r.set("from", Info::of(from));
    r.set(word, Info::listOf(std::move(rows)));
    if (to < shown) r.set("next", Info::of(to));
    if (p.subd) {
        const auto picked = pickedSubDIndices(doc, o.id, k);
        if (!picked.empty()) r.set("picked", ints(picked));
    }
    r.set("note", Info::of(p.subd ? "Each part's name (face@12, edge@40, vertex@7: its own id) lasts across edits that keep it; give "
                                        "names instead of indices. Indices are this SubD's control-net " + word +
                                        " from 0 (the parts Ctrl+Shift picks; 'picked' lists those picked now) and change after an edit."
                                  : std::string(k == PartKind::Face ? "Indices are this mesh's faces from 0"
                                                                    : "Indices are this mesh's " + word + " from 0 (corners at one place count once)") +
                                        ", as a click on one in a command gives it. They may change after any edit: list again after a change."));
    return r;
}

std::vector<int> pickedMeshFaceIndices(const Document& doc, ObjectId id)
{
    std::vector<int> out;
    for (const auto& [oid, fi] : doc.meshFaceParts())
        if (oid == id) out.push_back(fi);
    std::sort(out.begin(), out.end());
    return out;
}

std::string deleteMeshFaces(Document& doc, const std::vector<std::pair<ObjectId, int>>& faces)
{
    std::map<ObjectId, std::vector<int>> byObject;
    for (const auto& [id, fi] : faces) byObject[id].push_back(fi);
    int deleted = 0, meshes = 0, removed = 0;
    for (const auto& [id, which] : byObject) {
        const Object* o = doc.find(id);
        const ON_Mesh* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        if (!m) continue;
        MeshExtracted e = extractMeshFaces(*m, which);
        if (e.taken.m_F.Count() == 0) continue;
        deleted += e.taken.m_F.Count();
        ++meshes;
        if (e.rest.m_F.Count() == 0) {
            doc.remove(id);  // every face: the mesh goes
            ++removed;
        } else {
            doc.replace(id, e.rest);
        }
    }
    doc.setMeshFaceParts({});
    if (!deleted) return {};
    std::string msg = std::to_string(deleted) + (deleted == 1 ? " mesh face deleted" : " mesh faces deleted");
    if (meshes > 1) msg += " from " + std::to_string(meshes) + " meshes";
    msg += ".";
    if (removed) msg += " " + std::to_string(removed) + (removed == 1 ? " mesh had no faces left and was deleted." : " meshes had no faces left and were deleted.");
    return msg;
}

std::vector<PreviewMarks> meshFacePartMarks(const Document& doc)
{
    std::vector<PreviewMarks> out;
    const auto parts = doc.meshFaceParts();
    if (parts.empty()) return out;
    PreviewMarks marks;
    marks.color = ON_Color(31, 111, 235);  // blue, as a polysurface's faces picked on their own
    for (const auto& [id, fi] : parts) {
        const ON_Mesh* m = ON_Mesh::Cast(doc.find(id)->geometry.get());
        const ON_MeshFace& f = m->m_F[fi];
        ON_Polyline pl;
        for (int k = 0; k < (f.IsQuad() ? 4 : 3); ++k) pl.Append(m->Vertex(f.vi[k]));
        pl.Append(pl[0]);
        marks.curves.push_back(std::make_shared<ON_PolylineCurve>(pl));
    }
    out.push_back(std::move(marks));
    return out;
}

std::vector<int> pickedSubDIndices(const Document& doc, ObjectId id, PartKind k)
{
    std::vector<int> out;
    const Object* o = doc.find(id);
    const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    if (!s) return out;
    std::optional<SubDNumbering> n;
    for (const SubDPart& part : doc.subdParts()) {
        if (part.id != id || part.kind != subdKindOf(k)) continue;
        if (!n) n = subdNumbering(*s);
        if (const int i = n->indexOf(part); i >= 0) out.push_back(i);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string checkMeshSubDParts(const Document& doc, ObjectId id, const std::vector<int>& indices, PartKind k)
{
    const Object* o = doc.find(id);
    if (!o) return "No object with id " + std::to_string(id) + " (get_scene lists them).";
    if (!hasMeshSubDParts(*o->geometry)) return "Object " + std::to_string(id) + " is not a mesh or a SubD.";
    if (!doc.isVisible(*o)) return "Object " + std::to_string(id) + " is hidden: Show it first.";
    const std::string w = partWord(k);
    if (indices.empty()) return "Give at least one " + w + " index.";
    const int count = meshSubDPartCount(*o->geometry, k);
    std::vector<int> bad;
    for (int i : indices)
        if (i < 0 || i >= count) bad.push_back(i);
    if (bad.empty()) return {};
    std::string list;
    for (int i : bad) list += (list.empty() ? "" : ", ") + std::to_string(i);
    const std::string kind = ON_SubD::Cast(o->geometry.get()) ? "SubD " : "mesh ";
    return kind + std::to_string(id) + " has no " + (bad.size() > 1 ? std::string(partsWord(k)) : w) + " " + list + ": it has " +
           std::to_string(count) + " " + partsWord(k) + (count > 0 ? " (0-" + std::to_string(count - 1) + ")" : std::string()) +
           ". Nothing was changed. Indices may have changed after an edit: list_" + partsWord(k) + " again.";
}

ON_3dPoint meshSubDPartPoint(const ON_Geometry& g, PartKind k, int index)
{
    const auto parts = partsOf(g);
    if (!parts || index < 0 || index >= parts->count(k)) return ON_3dPoint::UnsetPoint;
    return parts->centre(k, index);
}

namespace {

std::string asked(const Prompt& prompt) { return prompt.text.empty() ? std::string() : " (its prompt: '" + prompt.text + "')"; }

// What kinds of a mesh's parts the prompt takes (by a click or a box).
bool meshTakes(const Prompt& p, PartKind k)
{
    if (k == PartKind::Face) return p.pickFaces && p.pickMeshFaces;
    if (k == PartKind::Edge) return p.pickMeshEdges;
    return p.pickMeshVertices;
}

std::string subdKindsText(unsigned bits)
{
    std::vector<std::string> w;
    if (bits & SubDPickVertices) w.push_back("vertices");
    if (bits & SubDPickEdges) w.push_back("edges");
    if (bits & SubDPickFaces) w.push_back("faces");
    std::string out;
    for (size_t i = 0; i < w.size(); ++i) out += (i ? (i + 1 == w.size() ? " or " : ", ") : "") + w[i];
    return out;
}

}  // namespace

PartsPicked selectMeshSubDParts(Document& doc, const Prompt* waiting, ObjectId id, const std::vector<int>& indices, PartKind k,
                                const std::string& mode)
{
    PartsPicked out;
    if (mode != "set" && mode != "add" && mode != "remove") {
        out.why = "mode is set, add or remove (not '" + mode + "').";
        return out;
    }
    if (std::string why = checkMeshSubDParts(doc, id, indices, k); !why.empty()) {
        out.why = why;
        return out;
    }
    const Object* o = doc.find(id);
    const std::string w = partsWord(k);
    if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
        (void)m;
        if (!waiting && k == PartKind::Face) {
            // Batch 30C (docs/commands/ai_native_schema.md): faces picked on their own, as a Ctrl+Shift click picks them
            // (Delete and DeleteMeshFaces delete only them, ExtractMeshFaces starts with them); the objects' selection
            // gives way.
            std::vector<std::pair<ObjectId, int>> picked = mode == "set" ? std::vector<std::pair<ObjectId, int>>{} : doc.meshFaceParts();
            for (int i : indices) {
                const auto key = std::make_pair(id, i);
                auto it = std::find(picked.begin(), picked.end(), key);
                if (mode == "remove") {
                    if (it != picked.end()) picked.erase(it);
                } else if (it == picked.end()) {
                    picked.push_back(key);
                }
            }
            doc.clearSelection();
            doc.setMeshFaceParts(picked);
            return out;
        }
        if (!waiting || !meshTakes(*waiting, k)) {
            out.why = std::string("A mesh's ") + w + " are picked for a command that asks for them" +
                      (waiting ? asked(*waiting) + ", and this one does not ask for mesh " + w + " now" : std::string()) +
                      ": start it first (a mesh edge or vertex command, ExtractMeshFaces ...), then select_parts gives it these "
                      "as a box over them would, or send_input part= one at a time. A mesh's faces can be picked with no "
                      "command running (then Delete or DeleteMeshFaces deletes them).";
            return out;
        }
        if (mode == "remove") {
            out.why = "A command takes a mesh's parts as they are given: mode remove does not apply (cancel with Escape and start again).";
            return out;
        }
        std::vector<std::pair<std::uint64_t, int>> parts;
        for (int i : indices)
            if (std::find(parts.begin(), parts.end(), std::make_pair(std::uint64_t(id), i)) == parts.end()) parts.emplace_back(id, i);
        out.input = k == PartKind::Face ? Input::pickedFaces(std::move(parts)) : Input::pickedEdges(std::move(parts));
        return out;
    }
    // A SubD: the document's picks.
    const unsigned bit = subdPickBit(subdKindOf(k));
    if (waiting && !(waiting->selectObjects && (waiting->subdParts & bit))) {
        if (waiting->subdParts & bit)
            out.why = "The command takes one SubD " + std::string(partWord(k)) + " at a time" + asked(*waiting) +
                      ": give it with send_input part={\"id\": " + std::to_string(id) + ", \"" + partWord(k) + "\": i}.";
        else if (waiting->subdParts)
            out.why = "The command asks for SubD " + subdKindsText(waiting->subdParts) + asked(*waiting) + ", not " + w + ".";
        else
            out.why = "A command is waiting" + asked(*waiting) +
                      " and does not take SubD parts now: finish it or cancel it (send_input key=Escape) first, then pick them "
                      "before the command that works on them.";
        return out;
    }
    const SubDNumbering n = subdNumbering(*ON_SubD::Cast(o->geometry.get()));
    if (mode == "set") doc.clearPointSelection();  // only these (a plain click in a part mode does the same)
    doc.clearSelection();                         // picked on their own: the objects' selection gives way
    for (int i : indices) {
        const SubDPart part{id, subdKindOf(k), n.idOf(k, i)};
        if (part.comp == 0) continue;
        doc.selectSubDPart(part, mode != "remove");
    }
    return out;
}

PartGiven meshSubDPartInput(const Document& doc, const Prompt& prompt, ObjectId id, PartKind k, int index)
{
    PartGiven g;
    if (std::string why = checkMeshSubDParts(doc, id, {index}, k); !why.empty()) {
        g.why = why;
        return g;
    }
    const Object* o = doc.find(id);
    const ON_3dPoint at = meshSubDPartPoint(*o->geometry, k, index);
    const std::string w = partWord(k);
    // Card CALL-SUBD (Prompt::subdMeshParts, Callout): a face where a face on any object is asked for, an edge where an
    // edge is, a vertex (Kind::Point at it, `object` and `part` set: a mesh's topology vertex, a SubD vertex's id) where
    // a face is (Callout's Scope=Vertex clicks near a corner).
    if (prompt.subdMeshParts && ((k == PartKind::Edge && prompt.pickEdges) || (k != PartKind::Edge && prompt.faceUnderCursor))) {
        int part = index;
        if (const auto* s = ON_SubD::Cast(o->geometry.get())) {
            part = int(subdNumbering(*s).idOf(k, index));
            if (part == 0) {
                g.why = "SubD " + std::to_string(id) + " has no " + w + " " + std::to_string(index) + " Sophicfire can pick. Nothing was given.";
                return g;
            }
        }
        if (k == PartKind::Face) g.input = Input::pickedFace(id, part, at);
        else if (k == PartKind::Edge) g.input = Input::pickedEdge(id, part, at);
        else {
            Input in = Input::picked(at);
            in.object = id;
            in.part = part;
            g.input = in;
        }
        return g;
    }
    if (ON_Mesh::Cast(o->geometry.get())) {
        if (!meshTakes(prompt, k)) {
            g.why = "The command is not asking for a mesh " + w + " now" + asked(prompt) + ". Nothing was given to it.";
            return g;
        }
        g.input = k == PartKind::Face ? Input::pickedFace(id, index, at) : Input::pickedEdge(id, index, at);
        return g;
    }
    const auto* s = ON_SubD::Cast(o->geometry.get());
    const unsigned bit = subdPickBit(subdKindOf(k));
    if (!(prompt.subdParts & bit)) {
        g.why = "The command is not asking for a SubD " + w + " now" + asked(prompt) +
                (prompt.subdParts ? " (it asks for SubD " + subdKindsText(prompt.subdParts) + ")" : std::string()) +
                ". Nothing was given to it.";
        return g;
    }
    const SubDNumbering n = subdNumbering(*s);
    const SubDPart part{id, subdKindOf(k), n.idOf(k, index)};
    if (part.comp == 0) {
        g.why = "SubD " + std::to_string(id) + " has no " + w + " " + std::to_string(index) + " Sophicfire can pick. Nothing was given.";
        return g;
    }
    if (prompt.selectObjects) {
        g.pick = part;  // collected, as a Ctrl+Shift click adds it
        return g;
    }
    if (k == PartKind::Edge) g.input = Input::pickedEdge(id, int(part.comp), at);
    else if (k == PartKind::Face) g.input = Input::pickedFace(id, int(part.comp), at);
    else {
        Input in = Input::picked(at);
        in.object = id;
        in.part = int(part.comp);
        g.input = in;
    }
    return g;
}

}  // namespace dn
