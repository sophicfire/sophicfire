// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshReduceCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/MeshBoolean.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SubD.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool startsWith(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }

std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Mesh* meshOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

std::vector<ObjectId> selectedMeshes(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (meshOf(doc, id)) ids.push_back(id);
    return ids;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// Adds `mesh` in place of / next to the object `like` (its layer, frame and attributes).
ObjectId addLike(Document& doc, const Object& like, const ON_Geometry& g)
{
    const ObjectId id = doc.add(g, like.layer, &like.frame);
    if (id) doc.copyAttributes(id, like.linetype, like.name, like.color);
    return id;
}

double distanceToMesh(const ON_Mesh& m, const ON_3dPoint& p)
{
    double best = ON_DBL_MAX;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a(m.m_V[F.vi[0]]), b(m.m_V[F.vi[1]]), c(m.m_V[F.vi[2]]), d(m.m_V[F.vi[3]]);
        ON_Triangle t(a, b, c);
        best = std::min(best, p.DistanceTo(t.ClosestPointTo(p)));
        if (F.IsQuad()) {
            ON_Triangle u(a, c, d);
            best = std::min(best, p.DistanceTo(u.ClosestPointTo(p)));
        }
    }
    return best;
}

// The mesh edges of meshes as lines to draw.
void addEdges(std::vector<PreviewPolyline>& out, const ON_Mesh& m)
{
    for (auto& run : meshEdgeRuns(m, false)) out.push_back(std::move(run));
}

}  // namespace

// ---------------------------------------------------------------- ReduceMesh

ReduceRequest& ReduceMeshCommand::remembered()
{
    static ReduceRequest r;
    return r;
}

long ReduceMeshCommand::faces(const Document& doc) const
{
    long n = 0;
    for (ObjectId id : m_targets)
        if (const ON_Mesh* m = meshOf(doc, id)) n += m->FaceCount();
    return n;
}

int ReduceMeshCommand::targetFor(const ON_Mesh& m) const
{
    // A face count is shared out over the meshes by their sizes; a percent applies to each (of its faces as they are;
    // the result is triangles).
    const long tris = m.FaceCount();
    double share = m_req.percent / 100.0;
    if (m_req.faces > 0 && m_total > 0) share = std::min(1.0, double(m_req.faces) / double(m_total));
    return int(std::max(4.0, std::round(tris * share)));
}

Prompt ReduceMeshCommand::prompt() const
{
    Prompt p;
    if (!m_options) {
        p.text = "Select meshes to reduce. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        return p;
    }
    if (!m_asking.empty()) {
        p.text = m_asking == "Percent" ? "Percent of the faces to keep <" + number(m_req.percent) + ">"
                                       : "Number of faces to keep <" + std::to_string(m_req.faces) + ">";
        return p;
    }
    p.text = "Press Enter to reduce, or change an option";
    p.options = {{"Percent", number(m_req.percent)},
                 {"FaceCount", std::to_string(std::max(m_req.faces, 0L))},  // batch 32A: a number (0: Percent decides), not "Off"
                 {"KeepBoundary", m_req.keepBoundary ? "Yes" : "No"},
                 {"KeepCreases", m_req.keepCreases ? "Yes" : "No"}};
    return p;
}

void ReduceMeshCommand::computePreview(const CommandContext& ctx)
{
    m_preview.clear();
    for (ObjectId id : m_targets)
        if (const ON_Mesh* m = meshOf(ctx.doc, id)) {
            ReduceSettings s;
            s.target = targetFor(*m);
            s.keepBoundary = m_req.keepBoundary;
            s.keepCreases = m_req.keepCreases;
            addEdges(m_preview, reduceMesh(*m, s));
        }
}

Step ReduceMeshCommand::start(CommandContext& ctx, const std::string&)
{
    m_targets = selectedMeshes(ctx.doc);
    if (!m_targets.empty()) return begin(ctx);
    return {Step::State::Continue, prompt(), {}};
}

Step ReduceMeshCommand::begin(CommandContext& ctx)
{
    m_options = true;
    m_total = faces(ctx.doc);
    if (!ctx.askReduce || !ctx.windows()) {
        computePreview(ctx);
        return {Step::State::Continue, prompt(), count(m_total, "face", "faces") + " selected."};
    }
    const auto chosen = ctx.askReduce(m_req, m_total, [this, &ctx](const ReduceRequest& r) {
        m_req = r;
        computePreview(ctx);
    });
    if (!chosen) {
        m_preview.clear();
        return {Step::State::Cancelled, {}, {}};
    }
    m_req = *chosen;
    return apply(ctx);
}

Step ReduceMeshCommand::input(CommandContext& ctx, const Input& in)
{
    auto cont = [&](std::string msg = {}) { return Step{Step::State::Continue, prompt(), std::move(msg)}; };
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_options) {
        if (in.kind != Input::Kind::Enter) return cont("Select meshes in a viewport, then press Enter.");
        m_targets = selectedMeshes(ctx.doc);
        if (m_targets.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
        return begin(ctx);
    }
    if (!m_asking.empty()) {
        if (in.kind == Input::Kind::Enter) {
            m_asking.clear();
            return cont();
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (m_asking == "Percent") {
            if (!v || *v <= 0 || *v >= 100) return cont("The percent is a number above 0 and below 100.");
            m_req.percent = *v;
            m_req.faces = 0;
        } else {
            if (!v || (*v != 0 && *v < 4) || std::floor(*v) != *v) return cont("The face count is a whole number, 4 or more (0: Percent decides).");
            m_req.faces = long(*v);
        }
        m_asking.clear();
        computePreview(ctx);
        return cont();
    }
    if (in.kind == Input::Kind::Enter) return apply(ctx);
    if (in.kind != Input::Kind::Text) return cont();
    std::string name = in.text, value;
    if (auto eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
    if (startsWith("Percent", name) || startsWith("FaceCount", name)) {
        m_asking = startsWith("Percent", name) ? "Percent" : "FaceCount";
        if (value.empty()) return cont();
        return input(ctx, Input::typed(value));
    }
    if (startsWith("KeepBoundary", name) || startsWith("KeepCreases", name)) {
        bool& b = startsWith("KeepBoundary", name) ? m_req.keepBoundary : m_req.keepCreases;
        b = value.empty() ? !b : startsWith("Yes", value);
        computePreview(ctx);
        return cont();
    }
    // A number alone: the percent.
    if (const auto v = parseNumber(in.text)) {
        m_asking = "Percent";
        return input(ctx, in);
    }
    return cont("Unknown option: \"" + in.text + "\"");
}

Step ReduceMeshCommand::apply(CommandContext& ctx)
{
    m_preview.clear();
    long before = 0, after = 0;
    for (ObjectId id : m_targets) {
        const ON_Mesh* m = meshOf(ctx.doc, id);
        if (!m) continue;
        ReduceSettings s;
        s.target = targetFor(*m);
        s.keepBoundary = m_req.keepBoundary;
        s.keepCreases = m_req.keepCreases;
        const ON_Mesh r = reduceMesh(*m, s);
        if (r.FaceCount() == 0) continue;
        before += m->FaceCount();
        after += r.FaceCount();
        ctx.doc.replace(id, r);
    }
    remembered() = m_req;
    if (!before) return {Step::State::Cancelled, {}, "Nothing was reduced."};
    return {Step::State::Done, {}, "Reduced from " + count(before, "face", "faces") + " to " + count(after, "face", "faces") + "."};
}

Preview ReduceMeshCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_options) return pv;
    pv.shapes = m_preview;
    pv.highlight = true;
    pv.quiet = m_targets;
    return pv;
}

// ---------------------------------------------------------------- the simple ones

MeshToolCommand::Remembered& MeshToolCommand::remembered()
{
    static Remembered r;
    return r;
}

const char* MeshToolCommand::name() const
{
    switch (m_kind) {
    case Kind::Quadrangulate: return "QuadrangulateMesh";
    case Kind::Rebuild: return "RebuildMesh";
    case Kind::ToNurb: return "MeshToNURB";
    case Kind::ExtractEdges: return "ExtractMeshEdges";
    case Kind::Count: return "PolygonCount";
    case Kind::CollapseArea: return "CollapseMeshFacesByArea";
    case Kind::CollapseEdge: return "CollapseMeshFacesByEdgeLength";
    case Kind::CollapseAspect: return "CollapseMeshFacesByAspectRatio";
    }
    return "";
}

static const char* edgeKindName(MeshEdgeKind k)
{
    switch (k) {
    case MeshEdgeKind::All: return "All";
    case MeshEdgeKind::Naked: return "Naked";
    case MeshEdgeKind::NonManifold: return "NonManifold";
    case MeshEdgeKind::Creases: return "Creases";
    }
    return "";
}

std::vector<ObjectId> MeshToolCommand::targets(const Document& doc) const
{
    if (m_kind != Kind::Count) return selectedMeshes(doc);
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && (ON_Mesh::Cast(o->geometry.get()) || cachedMesh(o->geometry))) ids.push_back(id);
    return ids;
}

Prompt MeshToolCommand::prompt() const
{
    Prompt p;
    if (m_confirm) {
        p.text = "That many faces make that many surfaces: slow, and a heavy polysurface. Go on? <No>";
        p.options = {{"Yes", ""}, {"No", ""}};
        return p;
    }
    if (!m_asking.empty()) {
        if (m_asking == "AngleTolerance") p.text = "Angle tolerance in degrees <" + number(m_values.angle) + ">";
        else if (m_asking == "Ratio") p.text = "Largest ratio of a quad's longest side to its shortest <" + number(m_values.ratio) + ">";
        else if (m_asking == "CreaseAngle") p.text = "Crease angle in degrees <" + number(m_values.creaseAngle) + ">";
        return p;
    }
    p.selectObjects = true;
    p.selectKinds = m_kind == Kind::Count ? SelectAnyKind : SelectMeshes;
    switch (m_kind) {
    case Kind::Quadrangulate:
        p.text = "Select meshes to quadrangulate. Press Enter when done";
        p.options = {{"AngleTolerance", number(m_values.angle)}, {"Ratio", number(m_values.ratio)}};
        break;
    case Kind::Rebuild: p.text = "Select meshes to rebuild. Press Enter when done"; break;
    case Kind::ToNurb:
        p.text = "Select meshes to turn into polysurfaces. Press Enter when done";
        p.options = {{"DeleteInput", m_values.deleteInput ? "Yes" : "No"}};
        break;
    case Kind::ExtractEdges:
        p.text = "Select meshes to extract edges from. Press Enter when done";
        p.options = {{"Type", edgeKindName(m_values.edges)}};
        if (m_values.edges == MeshEdgeKind::Creases) p.options.push_back({"CreaseAngle", number(m_values.creaseAngle)});
        break;
    case Kind::Count: p.text = "Select objects to count polygons of. Press Enter when done"; break;
    case Kind::CollapseArea:
        p.text = "Select meshes, then press Enter or type the area below which faces collapse <" + number(m_values.area) + ">";
        break;
    case Kind::CollapseEdge:
        p.text = "Select meshes, then press Enter or type the edge length below which edges collapse <" + number(m_values.length) + ">";
        break;
    case Kind::CollapseAspect:
        p.text = "Select meshes, then press Enter or type the aspect ratio above which faces collapse <" + number(m_values.aspect) + ">";
        break;
    }
    return p;
}

Step MeshToolCommand::start(CommandContext& ctx, const std::string&)
{
    // Commands with nothing to set run on what is selected at once.
    const bool noOptions = m_kind == Kind::Rebuild || m_kind == Kind::Count;
    if (noOptions && !targets(ctx.doc).empty()) return run(ctx);
    return cont();
}

Step MeshToolCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_confirm) {
        if (in.kind == Input::Kind::Text && startsWith("Yes", in.text)) return run(ctx);
        if (in.kind == Input::Kind::Enter || (in.kind == Input::Kind::Text && startsWith("No", in.text)))
            return {Step::State::Cancelled, {}, "Not converted."};
        return cont();
    }
    if (!m_asking.empty()) {
        if (in.kind == Input::Kind::Enter) {
            m_asking.clear();
            return cont();
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (m_asking == "Ratio") {
            if (!v || *v < 1) return cont("The ratio is a number of 1 or more.");
            m_values.ratio = *v;
        } else {
            if (!v || *v < 0 || *v > 180) return cont("The angle is from 0 to 180 degrees.");
            (m_asking == "CreaseAngle" ? m_values.creaseAngle : m_values.angle) = *v;
        }
        m_asking.clear();
        return cont();
    }
    if (in.kind == Input::Kind::Enter) {
        if (targets(ctx.doc).empty()) return {Step::State::Cancelled, {}, m_kind == Kind::Count ? "Nothing selected." : "No meshes selected."};
        return run(ctx);
    }
    if (in.kind != Input::Kind::Text) return cont();
    std::string name = in.text, value;
    if (auto eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
    const auto v = parseNumber(in.text);
    if (v && (m_kind == Kind::CollapseArea || m_kind == Kind::CollapseEdge || m_kind == Kind::CollapseAspect)) {
        if (m_kind == Kind::CollapseAspect ? *v < 1 : *v <= 0) return cont(m_kind == Kind::CollapseAspect ? "The ratio is 1 or more." : "The value must be above 0.");
        (m_kind == Kind::CollapseArea ? m_values.area : m_kind == Kind::CollapseEdge ? m_values.length : m_values.aspect) = *v;
        if (!targets(ctx.doc).empty()) return run(ctx);
        return cont();
    }
    if (m_kind == Kind::Quadrangulate && (startsWith("AngleTolerance", name) || startsWith("Ratio", name))) {
        m_asking = startsWith("Ratio", name) ? "Ratio" : "AngleTolerance";
        if (value.empty()) return cont();
        return input(ctx, Input::typed(value));
    }
    if (m_kind == Kind::ExtractEdges && startsWith("CreaseAngle", name)) {
        m_asking = "CreaseAngle";
        if (value.empty()) return cont();
        return input(ctx, Input::typed(value));
    }
    if (m_kind == Kind::ExtractEdges && startsWith("Type", name)) {
        if (value.empty()) {
            m_values.edges = MeshEdgeKind((int(m_values.edges) + 1) % 4);  // round the four
            return cont();
        }
        for (MeshEdgeKind k : {MeshEdgeKind::All, MeshEdgeKind::Naked, MeshEdgeKind::NonManifold, MeshEdgeKind::Creases})
            if (startsWith(edgeKindName(k), value)) {
                m_values.edges = k;
                return cont();
            }
        return cont("Choose All, Naked, NonManifold or Creases.");
    }
    if (m_kind == Kind::ExtractEdges)
        for (MeshEdgeKind k : {MeshEdgeKind::All, MeshEdgeKind::Naked, MeshEdgeKind::NonManifold, MeshEdgeKind::Creases})
            if (startsWith(edgeKindName(k), name) && lower(name).size() >= 2) {
                m_values.edges = k;
                return cont();
            }
    if (m_kind == Kind::ToNurb && startsWith("DeleteInput", name)) {
        m_values.deleteInput = value.empty() ? !m_values.deleteInput : startsWith("Yes", value);
        return cont();
    }
    return cont("Unknown option: \"" + in.text + "\"");
}

Step MeshToolCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = targets(ctx.doc);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    remembered() = m_values;
    Document& doc = ctx.doc;
    switch (m_kind) {
    case Kind::Count: {
        PolygonCount c;
        int others = 0;
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
                const PolygonCount k = polygonCount(*m);
                c.triangles += k.triangles, c.quads += k.quads, c.vertices += k.vertices;
            } else if (auto d = cachedMesh(o->geometry)) {
                c.triangles += d->triangleCount(), c.quads += d->quadCount(), c.vertices += long(d->vertices.size());
                ++others;
            }
        }
        std::string msg = count(long(ids.size()), "object", "objects") + ": " + count(c.triangles + c.quads, "polygon", "polygons") +
                          " (" + count(c.triangles, "triangle", "triangles") + ", " + count(c.quads, "quad", "quads") + "), " +
                          count(c.vertices, "vertex", "vertices") + ".";
        if (others) msg += " Surfaces and SubD count the faces they are drawn with.";
        return {Step::State::Done, {}, msg};
    }
    case Kind::ToNurb: {
        long faces = 0;
        for (ObjectId id : ids) faces += meshOf(doc, id)->FaceCount();
        if (faces > 10000 && !m_confirm) {
            m_confirm = true;
            return {Step::State::Continue, prompt(), count(faces, "face", "faces") + " selected."};
        }
        m_confirm = false;
        std::vector<ObjectId> made;
        int failed = 0;
        for (ObjectId id : ids) {
            const Object o = *doc.find(id);
            auto b = meshToNurb(*ON_Mesh::Cast(o.geometry.get()));
            const ObjectId nid = b ? addLike(doc, o, *b) : 0;
            if (!nid) {
                ++failed;
                continue;
            }
            made.push_back(nid);
            if (m_values.deleteInput) doc.remove(id);
        }
        if (made.empty()) return {Step::State::Cancelled, {}, "No polysurface could be made."};
        doc.setSelection(made);
        long surfaces = 0;
        for (ObjectId id : made) surfaces += ON_Brep::Cast(doc.find(id)->geometry.get())->m_F.Count();
        std::string msg = count(long(made.size()), "polysurface", "polysurfaces") + " of " + count(surfaces, "surface", "surfaces") + " made.";
        if (failed) msg += " " + count(failed, "mesh", "meshes") + " could not be converted.";
        return {Step::State::Done, {}, msg};
    }
    case Kind::ExtractEdges: {
        std::vector<ObjectId> made;
        for (ObjectId id : ids) {
            const Object o = *doc.find(id);
            for (const auto& run : meshEdges(*ON_Mesh::Cast(o.geometry.get()), m_values.edges, m_values.creaseAngle)) {
                if (run.size() < 2) continue;
                ON_Polyline pl;
                for (const auto& p : run) pl.Append(p);
                ON_PolylineCurve c(pl);
                if (const ObjectId nid = doc.add(c, o.layer)) made.push_back(nid);
            }
        }
        if (made.empty()) return {Step::State::Done, {}, std::string("No ") + (m_values.edges == MeshEdgeKind::All ? "" : lower(edgeKindName(m_values.edges)) + " ") + "edges found."};
        doc.setSelection(made);
        return {Step::State::Done, {}, count(long(made.size()), "curve", "curves") + " made from the edges."};
    }
    default: break;
    }
    long total = 0, changed = 0;
    std::string words;
    for (ObjectId id : ids) {
        ON_Mesh m(*meshOf(doc, id));
        long n = 0;
        switch (m_kind) {
        case Kind::Quadrangulate: n = quadrangulateMesh(m, m_values.angle, m_values.ratio); break;
        case Kind::Rebuild: {
            const std::string w = rebuildMesh(m);
            n = 1;
            if (!w.empty()) words = w;
            break;
        }
        case Kind::CollapseArea: n = collapseMeshFaces(m, CollapseBy::Area, m_values.area); break;
        case Kind::CollapseEdge: n = collapseMeshFaces(m, CollapseBy::EdgeLength, m_values.length); break;
        case Kind::CollapseAspect: n = collapseMeshFaces(m, CollapseBy::AspectRatio, m_values.aspect); break;
        default: break;
        }
        if (n <= 0) continue;
        total += n;
        ++changed;
        if (m.FaceCount() == 0) doc.remove(id);
        else doc.replace(id, m);
    }
    switch (m_kind) {
    case Kind::Quadrangulate:
        return {Step::State::Done, {}, total ? count(total, "pair of triangles", "pairs of triangles") + " made quads." : "No triangles could be joined into quads."};
    case Kind::Rebuild:
        return {Step::State::Done, {}, count(changed, "mesh", "meshes") + " rebuilt" + (words.empty() ? "" : " (" + words + " dropped)") + "; normals worked out again."};
    default:
        return {Step::State::Done, {}, total ? count(total, "face", "faces") + " collapsed and deleted." : "No faces to collapse."};
    }
}

// ---------------------------------------------------------------- ExtractMeshPart

Prompt ExtractMeshPartCommand::prompt() const
{
    Prompt p;
    p.text = "Select mesh faces in the parts to extract. Press Enter when done";
    p.pickFaces = p.pickMeshFaces = true;
    return p;
}

Step ExtractMeshPartCommand::start(CommandContext&, const std::string&) { return {Step::State::Continue, prompt(), {}}; }

Step ExtractMeshPartCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Faces) {
        const auto parts = in.kind == Input::Kind::Faces ? in.parts : std::vector<std::pair<std::uint64_t, int>>{{in.object, in.part}};
        for (const auto& [id, fi] : parts) {
            const ON_Mesh* m = id ? meshOf(ctx.doc, id) : nullptr;
            if (!m || fi < 0 || fi >= m->FaceCount()) continue;
            auto& list = m_faces[id];
            if (std::find(list.begin(), list.end(), fi) != list.end()) continue;
            for (int f : meshPart(*m, fi))
                if (std::find(list.begin(), list.end(), f) == list.end()) list.push_back(f);
        }
        return {Step::State::Continue, prompt(), {}};
    }
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Click mesh faces, then press Enter."};
    if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
    std::vector<ObjectId> made;
    long parts = 0;
    for (const auto& [id, faces] : m_faces) {
        const Object o = *ctx.doc.find(id);
        const ON_Mesh& m = *ON_Mesh::Cast(o.geometry.get());
        const ON_Mesh part = subMesh(m, faces), rest = withoutFaces(m, faces);
        if (part.FaceCount() == 0) continue;
        if (const ObjectId nid = addLike(ctx.doc, o, part)) made.push_back(nid);
        if (rest.FaceCount() == 0) ctx.doc.remove(id);
        else ctx.doc.replace(id, rest);
        ++parts;
    }
    if (made.empty()) return {Step::State::Cancelled, {}, "Nothing extracted."};
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, count(parts, "part", "parts") + " extracted."};
}

Preview ExtractMeshPartCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    for (const auto& [id, faces] : m_faces)
        if (const ON_Mesh* m = meshOf(ctx.doc, id)) addEdges(pv.shapes, subMesh(*m, faces));
    pv.highlight = true;
    return pv;
}

// ---------------------------------------------------------------- MeshSplit, MeshTrim

Prompt MeshCutCommand::prompt() const
{
    Prompt p;
    const bool cutters = (m_kind == Kind::Split) == (m_stage == 1);
    if (m_kind == Kind::Trim && m_stage == 1) {
        p.text = "Click the parts of meshes to trim away. Press Enter when done";
        p.pickFaces = p.pickMeshFaces = true;
        return p;
    }
    p.selectObjects = true;
    if (cutters) {
        p.text = "Select cutting objects (meshes, SubD, surfaces, polysurfaces). Press Enter when done";
        p.selectKinds = SelectMeshes | SelectSurfaces | SelectPolysurfaces;
    } else {
        p.text = "Select meshes to split. Press Enter when done";
        p.selectKinds = SelectMeshes;
    }
    return p;
}

std::vector<ON_Mesh> MeshCutCommand::cutterMeshes(const Document& doc, ObjectId except) const
{
    std::vector<ON_Mesh> out;
    for (ObjectId id : m_cutters) {
        if (id == except) continue;
        const Object* o = doc.find(id);
        if (!o) continue;
        if (auto m = meshOfObject(o->geometry)) out.push_back(*m);
        else if (const auto* b = ON_Brep::Cast(o->geometry.get())) out.push_back(closedMesh(*b, meshQuality(*b, 1)));
    }
    return out;
}

Step MeshCutCommand::start(CommandContext& ctx, const std::string&)
{
    // MeshSplit takes the meshes already selected as the ones to cut; MeshTrim the objects selected as cutters.
    const std::vector<ObjectId> sel = ctx.doc.selected();
    if (!sel.empty()) {
        if (m_kind == Kind::Split) m_meshes = selectedMeshes(ctx.doc);
        else m_cutters = sel;
        if (!(m_kind == Kind::Split ? m_meshes : m_cutters).empty()) {
            m_stage = 1;
            ctx.doc.clearSelection();
        }
    }
    return {Step::State::Continue, prompt(), {}};
}

Step MeshCutCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == 0) {
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), {}};
        if (m_kind == Kind::Split) m_meshes = selectedMeshes(ctx.doc);
        else
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id);
                    o && (ON_Mesh::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get())))
                    m_cutters.push_back(id);
        if ((m_kind == Kind::Split ? m_meshes : m_cutters).empty())
            return {Step::State::Cancelled, {}, m_kind == Kind::Split ? "No meshes selected." : "No cutting objects selected."};
        m_stage = 1;
        ctx.doc.clearSelection();
        return {Step::State::Continue, prompt(), {}};
    }
    if (m_kind == Kind::Split) {
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), {}};
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id);
                o && (ON_Mesh::Cast(o->geometry.get()) || ON_SubD::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get())))
                m_cutters.push_back(id);
        if (m_cutters.empty()) return {Step::State::Cancelled, {}, "No cutting objects selected."};
        return split(ctx);
    }
    // Trim: each click cuts away a part.
    if (in.kind == Input::Kind::Enter) {
        if (!m_trimmed) return {Step::State::Cancelled, {}, {}};
        return {Step::State::Done, {}, count(m_trimmed, "part", "parts") + " trimmed away."};
    }
    if (in.kind != Input::Kind::Face) return {Step::State::Continue, prompt(), "Click a mesh on the side to trim away."};
    return trimAt(ctx, in.object, in.point, in.part);
}

Step MeshCutCommand::split(CommandContext& ctx)
{
    std::vector<ObjectId> made;
    int splitCount = 0;
    for (ObjectId id : m_meshes) {
        const Object* found = ctx.doc.find(id);
        if (!found) continue;
        const Object o = *found;
        std::vector<ON_Mesh> pieces{*ON_Mesh::Cast(o.geometry.get())};
        for (const ON_Mesh& cutter : cutterMeshes(ctx.doc, id)) {
            std::vector<ON_Mesh> next;
            for (const ON_Mesh& p : pieces) {
                MeshBooleanResult r = meshCut(p, cutter);
                if (r.met && r.meshes.size() > 1)
                    for (auto& m : r.meshes) next.push_back(std::move(m));
                else next.push_back(p);
            }
            pieces = std::move(next);
        }
        if (pieces.size() < 2) continue;
        ++splitCount;
        ctx.doc.replace(id, pieces[0]);
        made.push_back(id);
        for (size_t i = 1; i < pieces.size(); ++i)
            if (const ObjectId nid = addLike(ctx.doc, o, pieces[i])) made.push_back(nid);
    }
    if (!splitCount) return {Step::State::Cancelled, {}, "The cutting objects do not cross the meshes: nothing split."};
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, count(splitCount, "mesh", "meshes") + " split into " + count(long(made.size()), "piece", "pieces") + "."};
}

Step MeshCutCommand::trimAt(CommandContext& ctx, ObjectId id, const ON_3dPoint& at, int face)
{
    const Object* found = id ? ctx.doc.find(id) : nullptr;
    const ON_Mesh* mesh = found ? ON_Mesh::Cast(found->geometry.get()) : nullptr;
    if (!mesh) return {Step::State::Continue, prompt(), "Click a mesh."};
    const Object o = *found;
    ON_3dPoint where = at;
    if (!where.IsValid() && face >= 0 && face < mesh->FaceCount()) {
        const ON_MeshFace& F = mesh->m_F[face];
        where = (ON_3dPoint(mesh->m_V[F.vi[0]]) + ON_3dPoint(mesh->m_V[F.vi[1]]) + ON_3dPoint(mesh->m_V[F.vi[2]])) / 3.0;
    }
    std::vector<ON_Mesh> pieces{*mesh};
    for (const ON_Mesh& cutter : cutterMeshes(ctx.doc, id)) {
        std::vector<ON_Mesh> next;
        for (const ON_Mesh& p : pieces) {
            MeshBooleanResult r = meshCut(p, cutter);
            if (r.met && r.meshes.size() > 1)
                for (auto& m : r.meshes) next.push_back(std::move(m));
            else next.push_back(p);
        }
        pieces = std::move(next);
    }
    if (pieces.size() < 2) return {Step::State::Continue, prompt(), "The cutting objects do not cross this mesh."};
    size_t gone = 0;
    double best = ON_DBL_MAX;
    for (size_t i = 0; i < pieces.size(); ++i)
        if (const double d = distanceToMesh(pieces[i], where); d < best) best = d, gone = i;
    ON_Mesh rest;
    for (size_t i = 0; i < pieces.size(); ++i)
        if (i != gone) rest.Append(pieces[i]);
    rest.ComputeFaceNormals();
    if (rest.FaceCount() == 0) ctx.doc.remove(id);
    else ctx.doc.replace(id, rest);
    ++m_trimmed;
    return {Step::State::Continue, prompt(), {}};
}

}  // namespace dn

DN_COMMAND("ReduceMesh", dn::ReduceMeshCommand())
DN_COMMAND("QuadrangulateMesh", dn::MeshToolCommand(dn::MeshToolCommand::Kind::Quadrangulate))
// RebuildMesh: its own command now (RebuildMeshCommand.cpp, with a face count).
DN_COMMAND("MeshToNURB", dn::MeshToolCommand(dn::MeshToolCommand::Kind::ToNurb))
DN_COMMAND("ExtractMeshEdges", dn::MeshToolCommand(dn::MeshToolCommand::Kind::ExtractEdges))
DN_COMMAND("PolygonCount", dn::MeshToolCommand(dn::MeshToolCommand::Kind::Count))
DN_COMMAND("CollapseMeshFacesByArea", dn::MeshToolCommand(dn::MeshToolCommand::Kind::CollapseArea))
DN_COMMAND("CollapseMeshFacesByEdgeLength", dn::MeshToolCommand(dn::MeshToolCommand::Kind::CollapseEdge))
DN_COMMAND("CollapseMeshFacesByAspectRatio", dn::MeshToolCommand(dn::MeshToolCommand::Kind::CollapseAspect))
DN_COMMAND("ExtractMeshPart", dn::ExtractMeshPartCommand())
DN_COMMAND("MeshSplit", dn::MeshCutCommand(dn::MeshCutCommand::Kind::Split))
DN_COMMAND("MeshTrim", dn::MeshCutCommand(dn::MeshCutCommand::Kind::Trim))
