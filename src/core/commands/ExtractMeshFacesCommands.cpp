// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtractMeshFacesCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

#include "core/MeshExtract.h"
#include "core/MeshSubDParts.h"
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
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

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

}  // namespace

ExtractMeshFacesCommand::Remembered& ExtractMeshFacesCommand::remembered()
{
    static Remembered r;
    return r;
}

ExtractMeshFacesCommand::ExtractMeshFacesCommand(Kind kind) : m_kind(kind), m_values(remembered()) {}

const char* ExtractMeshFacesCommand::name() const
{
    switch (m_kind) {
    case Kind::Pick: return "ExtractMeshFaces";
    case Kind::Connected: return "ExtractConnectedMeshFaces";
    case Kind::Area: return "ExtractMeshFacesByArea";
    case Kind::AspectRatio: return "ExtractMeshFacesByAspectRatio";
    case Kind::DraftAngle: return "ExtractMeshFacesByDraftAngle";
    case Kind::Duplicate: return "ExtractDuplicateMeshFaces";
    case Kind::Delete: return "DeleteMeshFaces";
    }
    return "";
}

Prompt ExtractMeshFacesCommand::prompt() const
{
    Prompt p;
    if (m_kind == Kind::Pick || m_kind == Kind::Delete) {
        p.text = m_kind == Kind::Pick ? "Select mesh faces to extract. Press Enter when done" : "Select mesh faces to delete. Press Enter when done";
        p.pickFaces = p.pickMeshFaces = true;
        return p;
    }
    if (m_kind == Kind::Connected) {
        if (m_askAngle) {
            p.text = "Angle tolerance (0: any angle) <" + number(m_values.angle) + ">";
            return p;
        }
        p.text = "Select a mesh face to start from";
        p.pickFaces = p.pickMeshFaces = true;
        p.options = {{"AngleTolerance", number(m_values.angle)}};
        return p;
    }
    if (m_stage == Stage::Select) {
        p.text = "Select meshes to extract faces from. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    switch (m_kind) {
    case Kind::Area:
        p.text = m_value == 0 ? "Minimum area <" + number(m_values.minArea) + ">" : "Maximum area <" + number(m_values.maxArea) + ">";
        break;
    case Kind::AspectRatio: p.text = "Extract faces with an aspect ratio greater than <" + number(m_values.aspectRatio) + ">"; break;
    case Kind::DraftAngle:
        if (m_stage == Stage::DirectionStart) p.text = "Start of the pull direction";
        else if (m_stage == Stage::DirectionEnd) p.text = "End of the pull direction";
        else {
            p.text = m_value == 0 ? "Minimum draft angle <" + number(m_values.minDraft) + ">"
                                  : "Maximum draft angle <" + number(m_values.maxDraft) + ">";
            p.options = {{"Direction", m_pull ? "Custom" : "CPlaneZ"}};
        }
        break;
    default: break;
    }
    return p;
}

Step ExtractMeshFacesCommand::start(CommandContext& ctx, const std::string&)
{
    if (m_kind == Kind::Pick || m_kind == Kind::Delete) {
        // Batch 30C (docs/commands/ai_native_schema.md): a mesh's faces picked before (Ctrl+Shift, select_parts) are the
        // ones it works on, at once.
        const auto before = ctx.doc.meshFaceParts();
        ctx.doc.clearSelection();
        if (!before.empty()) {
            m_faces = before;
            return input(ctx, Input::enter());
        }
        return cont();
    }
    if (m_kind == Kind::Connected) {
        ctx.doc.clearSelection();
        return cont();
    }
    if (!selectedMeshes(ctx.doc).empty()) return picked(ctx);
    return cont();
}

Step ExtractMeshFacesCommand::picked(CommandContext& ctx)
{
    if (m_kind == Kind::Duplicate) return run(ctx);
    m_stage = Stage::Value;
    m_value = 0;
    return cont();
}

Step ExtractMeshFacesCommand::next(CommandContext& ctx)
{
    if ((m_kind == Kind::Area || m_kind == Kind::DraftAngle) && m_value == 0) {
        m_value = 1;
        return cont();
    }
    return run(ctx);
}

Step ExtractMeshFacesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};

    if (m_kind == Kind::Pick || m_kind == Kind::Delete) {
        if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Faces) {
            std::vector<std::pair<std::uint64_t, int>> parts = in.kind == Input::Kind::Faces
                                                                   ? in.parts
                                                                   : std::vector<std::pair<std::uint64_t, int>>{{in.object, in.part}};
            for (const auto& [id, fi] : parts) {
                const ON_Mesh* m = id ? meshOf(ctx.doc, id) : nullptr;
                if (!m || fi < 0 || fi >= m->m_F.Count()) continue;
                const auto key = std::make_pair(ObjectId(id), fi);
                auto it = std::find(m_faces.begin(), m_faces.end(), key);
                if (it == m_faces.end()) m_faces.push_back(key);
                else if (in.kind == Input::Kind::Face) m_faces.erase(it);  // a click again on a chosen face drops it
            }
            return cont();
        }
        if (in.kind != Input::Kind::Enter) return cont("Click mesh faces (or drag a box over them), then press Enter.");
        if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
        if (m_kind == Kind::Delete) {
            const std::string said = deleteMeshFaces(ctx.doc, m_faces);
            return {said.empty() ? Step::State::Cancelled : Step::State::Done, {}, said.empty() ? "No faces chosen." : said};
        }
        std::map<ObjectId, std::vector<int>> byObject;
        for (const auto& [id, fi] : m_faces) byObject[id].push_back(fi);
        return extract(ctx, {byObject.begin(), byObject.end()}, "No faces chosen.");
    }

    if (m_kind == Kind::Connected) {
        if (m_askAngle) {
            if (in.kind == Input::Kind::Enter) {
                m_askAngle = false;
                return cont();
            }
            if (in.kind == Input::Kind::Text)
                if (const auto v = parseNumber(in.text)) {
                    if (*v < 0 || *v > 180) return cont("The angle must be from 0 to 180 degrees.");
                    m_values.angle = *v;
                    m_askAngle = false;
                    return cont();
                }
            return cont("Type an angle in degrees.");
        }
        if (in.kind == Input::Kind::Text) {
            if (isOption(in.text, "AngleTolerance")) {
                m_askAngle = true;
                return cont();
            }
            if (const auto v = parseNumber(in.text)) {  // the angle typed straight in
                if (*v < 0 || *v > 180) return cont("The angle must be from 0 to 180 degrees.");
                m_values.angle = *v;
                return cont();
            }
            return cont("Unknown input: \"" + in.text + "\"");
        }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Face) return cont("Click a face of a mesh.");
        const ON_Mesh* m = in.object ? meshOf(ctx.doc, in.object) : nullptr;
        if (!m || in.part < 0 || in.part >= m->m_F.Count()) return cont();
        return extract(ctx, {{ObjectId(in.object), connectedMeshFaces(*m, in.part, m_values.angle)}}, "No faces found.");
    }

    if (m_stage == Stage::Select) {
        if (in.kind != Input::Kind::Enter) return cont("Select meshes in a viewport, then press Enter.");
        if (selectedMeshes(ctx.doc).empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
        return picked(ctx);
    }
    if (m_stage == Stage::DirectionStart || m_stage == Stage::DirectionEnd) {
        if (in.kind != Input::Kind::Point) return cont("Pick a point.");
        if (m_stage == Stage::DirectionStart) {
            m_pullFrom = in.point;
            m_stage = Stage::DirectionEnd;
            return cont();
        }
        ON_3dVector d = in.point - m_pullFrom;
        if (!d.Unitize()) return cont("The two points are at one place: pick another.");
        m_pull = d;
        m_stage = Stage::Value;
        return cont();
    }
    // Stage::Value
    if (in.kind == Input::Kind::Enter) return next(ctx);
    if (in.kind != Input::Kind::Text) return cont();
    if (m_kind == Kind::DraftAngle && isOption(in.text, "Direction")) {
        m_stage = Stage::DirectionStart;
        return cont();
    }
    const auto v = parseNumber(in.text);
    if (!v) return cont("Unknown input: \"" + in.text + "\"");
    switch (m_kind) {
    case Kind::Area:
        if (*v < 0) return cont("The area cannot be negative.");
        (m_value == 0 ? m_values.minArea : m_values.maxArea) = *v;
        break;
    case Kind::AspectRatio:
        if (*v < 1) return cont("The aspect ratio must be at least 1.");
        m_values.aspectRatio = *v;
        break;
    case Kind::DraftAngle:
        if (*v < -90 || *v > 90) return cont("The draft angle must be from -90 to 90 degrees.");
        (m_value == 0 ? m_values.minDraft : m_values.maxDraft) = *v;
        break;
    default: break;
    }
    return next(ctx);
}

Step ExtractMeshFacesCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = selectedMeshes(ctx.doc);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    double lo = m_values.minArea, hi = m_values.maxArea;
    if (m_kind == Kind::Area && lo > hi) std::swap(lo, hi);
    double dlo = m_values.minDraft, dhi = m_values.maxDraft;
    if (dlo > dhi) std::swap(dlo, dhi);
    const ON_3dVector pull = m_pull ? *m_pull : ctx.cplane.zaxis;
    std::vector<std::pair<ObjectId, std::vector<int>>> faces;
    for (ObjectId id : ids) {
        const ON_Mesh& m = *meshOf(ctx.doc, id);
        switch (m_kind) {
        case Kind::Area: faces.emplace_back(id, meshFacesByArea(m, lo, hi)); break;
        case Kind::AspectRatio: faces.emplace_back(id, meshFacesByAspectRatio(m, m_values.aspectRatio)); break;
        case Kind::DraftAngle: faces.emplace_back(id, meshFacesByDraftAngle(m, pull, dlo, dhi)); break;
        case Kind::Duplicate: faces.emplace_back(id, duplicateMeshFaces(m)); break;
        default: break;
        }
    }
    const char* none = "";
    switch (m_kind) {
    case Kind::Area: none = "No faces with an area in that range."; break;
    case Kind::AspectRatio: none = "No faces that thin."; break;
    case Kind::DraftAngle: none = "No faces with a draft angle in that range."; break;
    case Kind::Duplicate: none = "No duplicate faces."; break;
    default: break;
    }
    return extract(ctx, faces, none);
}

Step ExtractMeshFacesCommand::extract(CommandContext& ctx, const std::vector<std::pair<ObjectId, std::vector<int>>>& faces,
                                      const char* none)
{
    // The run is finished (whatever it found): its values are kept for next time.
    remembered() = m_values;
    std::vector<ObjectId> made;
    size_t total = 0;
    for (const auto& [id, which] : faces) {
        if (which.empty()) continue;
        const Object* o = ctx.doc.find(id);
        const ON_Mesh* m = meshOf(ctx.doc, id);
        if (!o || !m) continue;
        const Object before = *o;
        MeshExtracted e = extractMeshFaces(*m, which);
        if (e.taken.m_F.Count() == 0) continue;
        total += size_t(e.taken.m_F.Count());
        if (e.rest.m_F.Count() == 0) ctx.doc.remove(id);
        else ctx.doc.replace(id, e.rest);
        if (const ObjectId nid = ctx.doc.add(e.taken, before.layer, &before.frame)) {
            ctx.doc.copyAttributes(nid, before.linetype, before.name, before.color);
            made.push_back(nid);
        }
    }
    if (made.empty()) return {Step::State::Cancelled, {}, none};
    ctx.doc.setSelection(made);
    return {Step::State::Done, {},
            count(total, "face", "faces") + " extracted" + (made.size() > 1 ? " into " + count(made.size(), "mesh", "meshes") : "") + "."};
}

Preview ExtractMeshFacesCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    // The chosen faces' outlines, highlighted.
    Preview pv;
    for (const auto& [id, fi] : m_faces)
        if (const ON_Mesh* m = meshOf(ctx.doc, id); m && fi >= 0 && fi < m->m_F.Count()) {
            const ON_MeshFace& f = m->m_F[fi];
            PreviewPolyline line;
            const int sides = f.IsQuad() ? 4 : 3;
            for (int k = 0; k <= sides; ++k) line.push_back(m->Vertex(f.vi[k % sides]));
            pv.shapes.push_back(std::move(line));
        }
    pv.highlight = !pv.shapes.empty();
    return pv;
}

}  // namespace dn

DN_COMMAND("ExtractMeshFaces", dn::ExtractMeshFacesCommand(dn::ExtractMeshFacesCommand::Kind::Pick))
DN_COMMAND("ExtractConnectedMeshFaces", dn::ExtractMeshFacesCommand(dn::ExtractMeshFacesCommand::Kind::Connected))
DN_COMMAND("ExtractMeshFacesByArea", dn::ExtractMeshFacesCommand(dn::ExtractMeshFacesCommand::Kind::Area))
DN_COMMAND("ExtractMeshFacesByAspectRatio", dn::ExtractMeshFacesCommand(dn::ExtractMeshFacesCommand::Kind::AspectRatio))
DN_COMMAND("ExtractMeshFacesByDraftAngle", dn::ExtractMeshFacesCommand(dn::ExtractMeshFacesCommand::Kind::DraftAngle))
DN_COMMAND("ExtractDuplicateMeshFaces", dn::ExtractMeshFacesCommand(dn::ExtractMeshFacesCommand::Kind::Duplicate))
DN_COMMAND("DeleteMeshFaces", dn::ExtractMeshFacesCommand(dn::ExtractMeshFacesCommand::Kind::Delete))  // batch 30C
