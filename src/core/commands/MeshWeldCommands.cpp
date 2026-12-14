// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshWeldCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <vector>

#include "core/MeshWeld.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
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

double& MeshWeldCommand::rememberedAngle(Kind kind)
{
    static double weld = 22.5, unweld = 22.5;
    return kind == Kind::Unweld ? unweld : weld;
}

bool& MeshWeldCommand::rememberedModifyNormals()
{
    static bool modify = true;
    return modify;
}

MeshWeldCommand::MeshWeldCommand(Kind kind)
    : m_kind(kind), m_angle(rememberedAngle(kind)), m_modifyNormals(rememberedModifyNormals())
{
}

const char* MeshWeldCommand::name() const
{
    switch (m_kind) {
    case Kind::Weld: return "Weld";
    case Kind::Unweld: return "Unweld";
    case Kind::Unify: return "UnifyMeshNormals";
    case Kind::Rebuild: return "RebuildMeshNormals";
    }
    return "";
}

Prompt MeshWeldCommand::selectPrompt() const
{
    Prompt p;
    switch (m_kind) {
    case Kind::Weld: p.text = "Select meshes to weld. Press Enter when done"; break;
    case Kind::Unweld: p.text = "Select meshes to unweld. Press Enter when done"; break;
    case Kind::Unify: p.text = "Select meshes to unify normals. Press Enter when done"; break;
    case Kind::Rebuild: p.text = "Select meshes to rebuild normals. Press Enter when done"; break;
    }
    p.selectObjects = true;
    return p;
}

Prompt MeshWeldCommand::anglePrompt() const
{
    Prompt p;
    p.text = "Angle tolerance <" + number(m_angle) + ">";
    if (m_kind == Kind::Unweld) p.options = {{"ModifyNormals", m_modifyNormals ? "Yes" : "No"}};
    return p;
}

Step MeshWeldCommand::start(CommandContext& ctx, const std::string&)
{
    if (!selectedMeshes(ctx.doc).empty()) return picked(ctx);
    return cont(selectPrompt());
}

Step MeshWeldCommand::picked(CommandContext& ctx)
{
    if (m_kind == Kind::Weld || m_kind == Kind::Unweld) {
        m_asking = true;
        return cont(anglePrompt());
    }
    return run(ctx);
}

Step MeshWeldCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_asking) {
        if (in.kind != Input::Kind::Enter) return cont(selectPrompt(), "Select meshes in a viewport, then press Enter.");
        if (selectedMeshes(ctx.doc).empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
        return picked(ctx);
    }
    if (in.kind == Input::Kind::Enter) return run(ctx);
    if (in.kind != Input::Kind::Text) return cont(anglePrompt());
    const std::string t = lower(in.text);
    if (m_kind == Kind::Unweld && !t.empty() && std::string("modifynormals").rfind(t, 0) == 0) {
        m_modifyNormals = !m_modifyNormals;
        return cont(anglePrompt());
    }
    if (const auto v = parseNumber(in.text)) {
        if (*v < 0 || *v > 180) return cont(anglePrompt(), "The angle must be from 0 to 180 degrees.");
        m_angle = *v;
        return run(ctx);
    }
    return cont(anglePrompt(), "Unknown input: \"" + in.text + "\"");
}

Step MeshWeldCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = selectedMeshes(ctx.doc);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    long before = 0, after = 0, turned = 0;
    for (ObjectId id : ids) {
        const auto* m = ON_Mesh::Cast(ctx.doc.find(id)->geometry.get());
        ON_Mesh mesh(*m);
        before += mesh.m_V.Count();
        switch (m_kind) {
        case Kind::Weld: after += weldMesh(mesh, m_angle, ctx.doc.absoluteTolerance()); break;
        case Kind::Unweld: after += unweldMesh(mesh, m_angle, m_modifyNormals); break;
        case Kind::Unify: turned += unifyMeshNormals(mesh); break;
        case Kind::Rebuild: rebuildMeshNormals(mesh); break;
        }
        ctx.doc.replace(id, mesh);
    }
    rememberedAngle(m_kind) = m_angle;
    if (m_kind == Kind::Unweld) rememberedModifyNormals() = m_modifyNormals;
    std::string msg;
    switch (m_kind) {
    case Kind::Weld:
        msg = "Welded: " + std::to_string(before) + " vertices -> " + std::to_string(after) + ".";
        // Nothing joined (marked 20261113-224430: two meshes side by side, "Weld does nothing"): say why.
        if (after == before)
            msg += " Nothing to weld: in each mesh the vertices at one place are shared already, or their faces bend more "
                   "than the angle. Weld works inside one mesh: to weld meshes that touch, Join them first.";
        break;
    case Kind::Unweld: msg = "Unwelded: " + std::to_string(before) + " vertices -> " + std::to_string(after) + "."; break;
    case Kind::Unify:
        msg = turned ? std::to_string(turned) + (turned == 1 ? " face turned." : " faces turned.") : "The faces already agree.";
        break;
    case Kind::Rebuild:
        msg = "Normals rebuilt on " + std::to_string(ids.size()) + (ids.size() == 1 ? " mesh." : " meshes.");
        break;
    }
    return {Step::State::Done, {}, msg};
}

}  // namespace dn

DN_COMMAND("Weld", dn::MeshWeldCommand(dn::MeshWeldCommand::Kind::Weld))
DN_COMMAND("Unweld", dn::MeshWeldCommand(dn::MeshWeldCommand::Kind::Unweld))
DN_COMMAND("UnifyMeshNormals", dn::MeshWeldCommand(dn::MeshWeldCommand::Kind::Unify))
DN_COMMAND("RebuildMeshNormals", dn::MeshWeldCommand(dn::MeshWeldCommand::Kind::Rebuild))
