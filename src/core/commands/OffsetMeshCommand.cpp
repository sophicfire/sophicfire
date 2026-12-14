// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OffsetMeshCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <vector>

#include "core/MeshEditing.h"
#include "core/MeshOffset.h"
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

std::vector<ObjectId> selectedMeshes(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (ON_Mesh::Cast(o->geometry.get())) ids.push_back(id);
    return ids;
}

}  // namespace

OffsetMeshCommand::Remembered& OffsetMeshCommand::remembered()
{
    static Remembered r;
    return r;
}

Prompt OffsetMeshCommand::prompt() const
{
    Prompt p;
    if (!m_asking) {
        p.text = "Select meshes to offset. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = "Offset distance <" + number(m_values.distance) + ">";
    p.options = {{"Solid", m_values.solid ? "Yes" : "No"},
                 {"BothSides", m_values.bothSides ? "Yes" : "No"},
                 {"FlipDirection", {}}};
    return p;
}

Step OffsetMeshCommand::start(CommandContext& ctx, const std::string&)
{
    m_asking = !selectedMeshes(ctx.doc).empty();
    return {Step::State::Continue, prompt(), {}};
}

Step OffsetMeshCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_asking) {
        if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), "Select meshes in a viewport, then press Enter."};
        if (selectedMeshes(ctx.doc).empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
        m_asking = true;
        return {Step::State::Continue, prompt(), {}};
    }
    if (in.kind == Input::Kind::Enter) return run(ctx);
    if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(), {}};
    if (isOption(in.text, "Solid")) {
        m_values.solid = !m_values.solid;
        return {Step::State::Continue, prompt(), {}};
    }
    if (isOption(in.text, "BothSides")) {
        m_values.bothSides = !m_values.bothSides;
        return {Step::State::Continue, prompt(), {}};
    }
    if (isOption(in.text, "FlipDirection")) {
        m_flip = !m_flip;
        return {Step::State::Continue, prompt(), m_flip ? "Offsetting against the normals." : "Offsetting along the normals."};
    }
    if (const auto v = parseNumber(in.text)) {
        if (!(*v > 0)) return {Step::State::Continue, prompt(), "The distance must be more than 0 (FlipDirection offsets the other way)."};
        m_values.distance = *v;
        return run(ctx);
    }
    return {Step::State::Continue, prompt(), "Unknown input: \"" + in.text + "\""};
}

Step OffsetMeshCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = selectedMeshes(ctx.doc);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    const double distance = m_flip ? -m_values.distance : m_values.distance;
    std::vector<ObjectId> made;
    long flipped = 0;
    for (ObjectId id : ids) {
        const Object o = *ctx.doc.find(id);
        const MeshOffsetResult r = offsetMesh(*ON_Mesh::Cast(o.geometry.get()), distance, m_values.solid, m_values.bothSides);
        flipped += r.flipped;
        if (r.meshes.empty()) continue;
        if (m_values.solid) {
            ctx.doc.replace(id, r.meshes[0]);
            made.push_back(id);
            continue;
        }
        for (const ON_Mesh& m : r.meshes)
            if (const ObjectId nid = ctx.doc.add(m, o.layer, &o.frame)) {
                ctx.doc.copyAttributes(nid, o.linetype, o.name, o.color);
                made.push_back(nid);
            }
    }
    remembered() = m_values;
    ctx.doc.setSelection(made);
    std::string msg = m_values.solid ? "Offset into " + std::to_string(made.size()) + (made.size() == 1 ? " solid mesh." : " solid meshes.")
                                     : std::to_string(made.size()) + (made.size() == 1 ? " offset mesh made." : " offset meshes made.");
    if (flipped)
        msg += " Warning: " + std::to_string(flipped) + (flipped == 1 ? " face turned" : " faces turned") +
               " inside out: the distance is more than the radius of the curve there, so the offset crosses itself.";
    return {Step::State::Done, {}, msg};
}

Preview OffsetMeshCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    // Arrows along the offset direction at some of the faces (both ways with BothSides).
    Preview pv;
    if (!m_asking) return pv;
    for (ObjectId id : selectedMeshes(ctx.doc)) {
        const auto* m = ON_Mesh::Cast(ctx.doc.find(id)->geometry.get());
        const int nf = m->m_F.Count();
        const int step = std::max(1, nf / 24);
        for (int f = 0; f < nf; f += step) {
            ON_3dVector n = faceNormal(*m, f);
            if (n.IsZero()) continue;
            if (m_flip) n = -n;
            const ON_MeshFace& face = m->m_F[f];
            const int sides = face.IsQuad() ? 4 : 3;
            ON_3dPoint c = ON_3dPoint::Origin;
            for (int k = 0; k < sides; ++k) c += m->Vertex(face.vi[k]);
            c = c / sides;
            pv.arrows.push_back({c, n, 1});
            if (m_values.bothSides) pv.arrows.push_back({c, -n, 1});
        }
    }
    return pv;
}

}  // namespace dn

DN_COMMAND("OffsetMesh", dn::OffsetMeshCommand())
