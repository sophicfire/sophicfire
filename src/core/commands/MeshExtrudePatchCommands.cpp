// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtrudeMesh, MeshPatch, PatchSingleFace, MatchMeshEdge, ExtractControlPolygon (docs/commands/mesh_extrude_patch.md).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>

#include "core/Command.h"
#include "core/MeshExtrudePatch.h"
#include "core/MeshHoles.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string count(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Mesh* meshOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

// "Name" or "Name=Value": the name (lower case) and the value (lower case).
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {lower(text), {}};
    return {lower(text.substr(0, eq)), lower(text.substr(eq + 1))};
}
bool is(const std::string& typed, const char* option) { return !typed.empty() && lower(option).rfind(typed, 0) == 0; }

std::string closedText(const ON_Mesh& m) { return m.IsClosed() ? "The mesh is closed." : "The mesh is still open."; }

// ---------------------------------------------------------------- ExtrudeMesh

struct ExtrudeMeshValues {
    double distance = 1;
    bool vector = false;  // Direction=Vector: along the construction plane's normal
    bool solid = true;
};
ExtrudeMeshValues& rememberedExtrude()
{
    static ExtrudeMeshValues v;
    return v;
}

class ExtrudeMeshCommand : public Command {
public:
    ExtrudeMeshCommand() : m_v(rememberedExtrude()) {}
    const char* name() const override { return "ExtrudeMesh"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        for (ObjectId id : ctx.doc.selected())
            if (meshOf(ctx.doc, id)) m_whole.push_back(id);
        if (!m_whole.empty()) return toDistance(ctx);
        return cont(prompt(ctx));
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt(ctx));
        switch (m_stage) {
        case Stage::Faces:
            if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Faces) {
                auto parts = in.kind == Input::Kind::Faces ? in.parts : std::vector<std::pair<std::uint64_t, int>>{{in.object, in.part}};
                for (const auto& [id, f] : parts) {
                    const ON_Mesh* m = meshOf(ctx.doc, id);
                    if (!m || f < 0 || f >= m->m_F.Count()) continue;
                    auto& list = m_faces[ObjectId(id)];
                    auto it = std::find(list.begin(), list.end(), f);
                    if (it == list.end()) list.push_back(f);
                    else if (in.kind == Input::Kind::Face) list.erase(it);
                }
                return cont(prompt(ctx));
            }
            if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Click mesh faces, then press Enter.");
            if (pickedFaces() == 0) {
                m_stage = Stage::Meshes;
                return cont(prompt(ctx));
            }
            return toDistance(ctx);
        case Stage::Meshes:
            if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Select meshes, then press Enter.");
            for (ObjectId id : ctx.doc.selected())
                if (meshOf(ctx.doc, id)) m_whole.push_back(id);
            if (m_whole.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
            return toDistance(ctx);
        case Stage::Distance: {
            if (in.kind == Input::Kind::Enter) return finish(ctx, m_v.distance);
            if (in.kind == Input::Kind::Point) return finish(ctx, (in.point - m_base) * axis(ctx));
            if (in.kind == Input::Kind::Text) {
                if (auto v = parseNumber(in.text)) return finish(ctx, *v);
                if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return finish(ctx, (*p - m_base) * axis(ctx));
                return cont(prompt(ctx), "Type a distance.");
            }
            return cont(prompt(ctx));
        }
        }
        return cont(prompt(ctx));
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::Distance || !cursor.IsValid()) return pv;
        const double d = (cursor - m_base) * axis(ctx);
        if (std::abs(d) < 1e-9) return pv;
        for (auto& [id, m] : results(ctx, d))
            for (auto& piece : wireframe(m)) pv.shapes.push_back(std::move(piece));
        pv.guides = {{m_base, m_base + d * axis(ctx)}};
        pv.highlight = true;
        pv.readout = lengthText(ctx.doc, d);
        return pv;
    }

private:
    enum class Stage { Faces, Meshes, Distance };

    int pickedFaces() const
    {
        int n = 0;
        for (const auto& [id, f] : m_faces) n += int(f.size());
        return n;
    }

    Prompt prompt(const CommandContext&) const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Faces:
            p.text = pickedFaces() ? "Mesh faces to extrude. Press Enter when done"
                                   : "Mesh faces to extrude (Enter: whole meshes)";
            p.pickFaces = p.pickMeshFaces = true;
            break;
        case Stage::Meshes:
            p.text = "Meshes to extrude. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            break;
        case Stage::Distance:
            p.text = "Extrusion distance <" + number(m_v.distance) + ">";
            p.constrainTo = m_line;
            break;
        }
        p.options = {{"Direction", m_v.vector ? "Vector" : "Normal"}};
        if (m_stage != Stage::Faces && !m_whole.empty()) p.options.push_back({"Solid", m_v.solid ? "Yes" : "No"});
        return p;
    }

    bool option(const std::string& text)
    {
        const auto [n, v] = splitOption(text);
        if (is(n, "Direction") && n.size() >= 2) {
            m_v.vector = v.empty() ? !m_v.vector : is(v, "Vector");
            return true;
        }
        if (is(n, "Solid") && !m_whole.empty()) {
            m_v.solid = v.empty() ? !m_v.solid : is(v, "Yes");
            return true;
        }
        return false;
    }

    // Where the distance is measured from, and along which way (the faces' mean normal, or the plane's normal).
    ON_3dVector axis(const CommandContext& ctx) const
    {
        if (m_v.vector) return ctx.cplane.zaxis;
        return m_normal;
    }

    Step toDistance(CommandContext& ctx)
    {
        m_stage = Stage::Distance;
        ON_3dPoint c(0, 0, 0);
        ON_3dVector n(0, 0, 0);
        int k = 0;
        auto addFace = [&](const ON_Mesh& m, int f) {
            const ON_MeshFace& F = m.m_F[f];
            const int corners = F.IsQuad() ? 4 : 3;
            ON_3dPoint fc(0, 0, 0);
            for (int i = 0; i < corners; ++i) fc += m.Vertex(F.vi[i]);
            c += fc / corners;
            ON_3dVector fn;
            if (F.ComputeFaceNormal(m.m_V.Array(), fn)) n += fn;
            ++k;
        };
        for (const auto& [id, fs] : m_faces)
            if (const ON_Mesh* m = meshOf(ctx.doc, id))
                for (int f : fs) addFace(*m, f);
        for (ObjectId id : m_whole)
            if (const ON_Mesh* m = meshOf(ctx.doc, id)) {
                c += m->BoundingBox().Center() * double(m->m_F.Count() ? 1 : 0);
                ++k;
                for (int f = 0; f < m->m_F.Count(); ++f) {
                    ON_3dVector fn;
                    if (m->m_F[f].ComputeFaceNormal(m->m_V.Array(), fn)) n += fn;
                }
            }
        m_base = k ? ON_3dPoint(c / k) : ON_3dPoint::Origin;
        if (!n.Unitize()) n = ctx.cplane.zaxis;
        m_normal = n;
        m_line = ON_Line(m_base, m_base + axis(ctx));
        return cont(prompt(ctx));
    }

    std::vector<std::pair<ObjectId, ON_Mesh>> results(const CommandContext& ctx, double d, std::string* why = nullptr) const
    {
        std::vector<std::pair<ObjectId, ON_Mesh>> out;
        const ON_3dVector vec = m_v.vector ? ctx.cplane.zaxis * d : ON_3dVector::UnsetVector;
        for (const auto& [id, fs] : m_faces)
            if (const ON_Mesh* m = meshOf(ctx.doc, id); m && !fs.empty()) {
                ExtrudeMeshResult r = extrudeMeshFaces(*m, fs, d, vec);
                if (r.ok) out.emplace_back(id, std::move(r.mesh));
                else if (why && why->empty()) *why = r.why;
            }
        for (ObjectId id : m_whole)
            if (const ON_Mesh* m = meshOf(ctx.doc, id)) {
                ExtrudeMeshResult r = extrudeWholeMesh(*m, d, vec, m_v.solid);
                if (r.ok) out.emplace_back(id, std::move(r.mesh));
                else if (why && why->empty()) *why = r.why;
            }
        return out;
    }

    Step finish(CommandContext& ctx, double d)
    {
        if (std::abs(d) <= ctx.doc.absoluteTolerance()) return cont(prompt(ctx), "The distance must not be 0.");
        m_v.distance = d;
        std::string why;
        auto made = results(ctx, d, &why);
        rememberedExtrude() = m_v;
        if (made.empty()) return {Step::State::Cancelled, {}, why.empty() ? "Nothing was extruded." : why};
        int closed = 0;
        for (auto& [id, m] : made) {
            ctx.doc.replace(id, m);
            closed += m.IsClosed() ? 1 : 0;
        }
        std::string msg = "Extruded " + count(int(made.size()), "mesh", "meshes") + ".";
        msg += closed == int(made.size()) ? " Closed." : " Still open.";
        return {Step::State::Done, {}, msg};
    }

    ExtrudeMeshValues m_v;
    Stage m_stage = Stage::Faces;
    std::map<ObjectId, std::vector<int>> m_faces;
    std::vector<ObjectId> m_whole;
    ON_3dPoint m_base = ON_3dPoint::Origin;
    ON_3dVector m_normal = ON_3dVector::ZAxis;
    ON_Line m_line;
};

// ---------------------------------------------------------------- MeshPatch

int& rememberedDensity()
{
    static int d = 1;  // 0 Low, 1 Medium, 2 High
    return d;
}
const char* densityName(int d) { return d == 0 ? "Low" : d == 2 ? "High" : "Medium"; }
int densityFaces(int d) { return d == 0 ? 6 : d == 2 ? 24 : 12; }

class MeshPatchCommand : public Command {
public:
    MeshPatchCommand() : m_density(rememberedDensity()) {}
    const char* name() const override { return "MeshPatch"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            const auto [n, v] = splitOption(in.text);
            if (!is(n, "Density")) return cont(prompt(), "Unknown option: \"" + in.text + "\"");
            if (v.empty()) m_density = (m_density + 1) % 3;
            else m_density = is(v, "Low") ? 0 : is(v, "High") ? 2 : 1;
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select curves or points, then press Enter.");
        std::vector<std::vector<ON_3dPoint>> pieces;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                std::vector<ON_3dPoint> pl;
                const int n = 64;
                for (int i = 0; i <= n; ++i) pl.push_back(c->PointAt(c->Domain().ParameterAt(double(i) / n)));
                pieces.push_back(pl);
            } else if (const auto* p = ON_Point::Cast(o->geometry.get())) {
                pieces.push_back({p->point});
            }
        }
        rememberedDensity() = m_density;
        if (pieces.empty()) return {Step::State::Cancelled, {}, "Select curves or points that go round an area."};
        std::string why;
        ON_Mesh m = meshPatch(pieces, densityFaces(m_density), ctx.cplane.zaxis, why);
        if (m.m_F.Count() == 0) return {Step::State::Cancelled, {}, why};
        const ObjectId id = ctx.doc.add(m);
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, "Mesh patch made (" + count(m.m_F.Count(), "face", "faces") + ")."};
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Curves or points round the patch. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectCurves | SelectPoints;
        p.options = {{"Density", densityName(m_density)}};
        return p;
    }
    int m_density;
};

// ---------------------------------------------------------------- PatchSingleFace

class PatchSingleFaceCommand : public Command {
public:
    const char* name() const override { return "PatchSingleFace"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Curve) return cont(prompt(), "Click an edge of a hole in a mesh.");
        const ON_Mesh* m = meshOf(ctx.doc, in.object);
        if (!m || !in.point.IsValid()) return cont(prompt(), "That is not a mesh. Click an edge of a hole in a mesh.");
        const std::vector<MeshHole> holes = meshHoles(*m);
        if (holes.empty()) return cont(prompt(), "This mesh has no holes.");
        const double size = m->BoundingBox().Diagonal().Length();
        const int h = holeNear(holes, in.point, std::max(ctx.doc.absoluteTolerance(), 1e-6 * size));
        if (h < 0) return cont(prompt(), "That edge is not on a hole. Click an edge only one face uses.");
        ON_Mesh mesh(*m);
        if (!patchSingleFace(mesh, holes[size_t(h)])) return cont(prompt(), "This hole could not be patched: it crosses itself when laid flat.");
        ctx.doc.replace(in.object, mesh);
        return {Step::State::Done, {}, "Patched with one face. " + closedText(mesh)};
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Edge of the hole to patch";
        p.pickCurve = true;
        return p;
    }
};

// ---------------------------------------------------------------- MatchMeshEdge

struct MatchValues {
    bool toFirst = false;
    double distance = 1;
};
MatchValues& rememberedMatch()
{
    static MatchValues v;
    return v;
}

class MatchMeshEdgeCommand : public Command {
public:
    MatchMeshEdgeCommand() : m_v(rememberedMatch()) {}
    const char* name() const override { return "MatchMeshEdge"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_askDistance) {
            m_askDistance = false;
            if (in.kind == Input::Kind::Text) {
                auto v = parseNumber(in.text);
                if (!v || !(*v > 0)) return cont(prompt(), "Type a distance more than 0.");
                m_v.distance = *v;
            }
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            const auto [n, v] = splitOption(in.text);
            if (is(n, "Mode")) {
                m_v.toFirst = v.empty() ? !m_v.toFirst : is(v, "ToFirst");
                return cont(prompt());
            }
            if (is(n, "Distance")) {
                if (v.empty()) m_askDistance = true;
                else if (auto d = parseNumber(v); d && *d > 0) m_v.distance = *d;
                else return cont(prompt(), "Type a distance more than 0.");
                return cont(prompt());
            }
            return cont(prompt(), "Unknown option: \"" + in.text + "\"");
        }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Curve || !meshOf(ctx.doc, in.object) || !in.point.IsValid())
            return cont(prompt(), "Click an open edge of a mesh.");
        if (!m_first) {
            m_first = in.object;
            m_at = in.point;
            return cont(prompt());
        }
        if (in.object == m_first) return cont(prompt(), "Click an open edge of the other mesh.");
        ON_Mesh a(*meshOf(ctx.doc, m_first)), b(*meshOf(ctx.doc, in.object));
        MatchMeshResult r = matchMeshEdges(a, m_at, b, in.point, m_v.toFirst ? MatchMeshMode::ToFirst : MatchMeshMode::Average,
                                           m_v.distance, ctx.doc.absoluteTolerance());
        rememberedMatch() = m_v;
        if (!r.ok) return {Step::State::Cancelled, {}, r.why};
        ctx.doc.replace(m_first, a);
        ctx.doc.replace(in.object, b);
        return {Step::State::Done, {},
                "Edges matched: " + count(r.moved, "vertex", "vertices") + " moved, " + count(r.inserted, "vertex", "vertices") +
                    " added. Weld to close the seam."};
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_askDistance) {
            p.text = "Farthest a vertex may move <" + number(m_v.distance) + ">";
            return p;
        }
        p.text = m_first ? "Open edge of the second mesh" : "Open edge of the first mesh";
        p.pickCurve = true;
        p.options = {{"Mode", m_v.toFirst ? "ToFirst" : "Average"}, {"Distance", number(m_v.distance)}};
        return p;
    }

    MatchValues m_v;
    bool m_askDistance = false;
    ObjectId m_first = 0;
    ON_3dPoint m_at;
};

// ---------------------------------------------------------------- ExtractControlPolygon

class ExtractControlPolygonCommand : public Command {
public:
    const char* name() const override { return "ExtractControlPolygon"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!subds(ctx).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select SubD objects, then press Enter.");
        return run(ctx);
    }

private:
    static std::vector<ObjectId> subds(const CommandContext& ctx)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_SubD::Cast(o->geometry.get())) ids.push_back(id);
        return ids;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "SubD objects to take the control net from. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        return p;
    }
    Step run(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        for (ObjectId id : subds(ctx)) {
            const ON_Mesh m = controlPolygonMesh(*ON_SubD::Cast(ctx.doc.find(id)->geometry.get()));
            if (m.m_F.Count())
                if (const ObjectId k = ctx.doc.add(m)) made.push_back(k);
        }
        if (made.empty()) return {Step::State::Cancelled, {}, "Select SubD objects first."};
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, count(int(made.size()), "control polygon", "control polygons") + " made."};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ExtrudeMesh", dn::ExtrudeMeshCommand())
DN_COMMAND("MeshPatch", dn::MeshPatchCommand())
DN_COMMAND("PatchSingleFace", dn::PatchSingleFaceCommand())
DN_COMMAND("MatchMeshEdge", dn::MatchMeshEdgeCommand())
DN_COMMAND("ExtractControlPolygon", dn::ExtractControlPolygonCommand())
