// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshHoleCommands.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <vector>

#include "core/MeshHoles.h"
#include "core/MeshPrimitives.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

std::vector<ObjectId> selectedMeshes(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (ON_Mesh::Cast(o->geometry.get())) ids.push_back(id);
    return ids;
}

std::string count(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

bool& MeshHoleCommand::rememberedFillOuter()
{
    static bool fillOuter = false;
    return fillOuter;
}

MeshHoleCommand::MeshHoleCommand(Kind kind) : m_kind(kind), m_fillOuter(rememberedFillOuter()) {}

const char* MeshHoleCommand::name() const
{
    switch (m_kind) {
    case Kind::FillOne: return "FillMeshHole";
    case Kind::FillAll: return "FillMeshHoles";
    case Kind::Dup: return "DupMeshHoleBoundary";
    }
    return "";
}

Prompt MeshHoleCommand::prompt() const
{
    Prompt p;
    switch (m_kind) {
    case Kind::FillOne:
        p.text = "Select an edge of a mesh hole";
        p.pickCurve = true;  // a click gives the mesh under it and the point on its edges nearest the click
        break;
    case Kind::FillAll:
        p.text = "Select meshes to fill holes. Press Enter when done";
        p.selectObjects = true;
        p.options = {{"FillOuter", m_fillOuter ? "Yes" : "No"}};
        break;
    case Kind::Dup:
        p.text = "Select meshes for hole boundaries. Press Enter when done";
        p.selectObjects = true;
        break;
    }
    return p;
}

Step MeshHoleCommand::start(CommandContext& ctx, const std::string&)
{
    if (m_kind != Kind::FillOne && !selectedMeshes(ctx.doc).empty()) {
        // Batch 29B (docs/commands/mcp_ai_round3.md): options typed with the name are given first.
        if (!ctx.optionsWaiting) return run(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return cont(p);
    }
    return cont(prompt());
}

Step MeshHoleCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_kind == Kind::FillOne) return fillOne(ctx, in);
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (m_kind == Kind::FillAll && !t.empty() && std::string("fillouter").rfind(t, 0) == 0) {
            m_fillOuter = !m_fillOuter;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select meshes in a viewport, then press Enter.");
    if (selectedMeshes(ctx.doc).empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    return run(ctx);
}

Step MeshHoleCommand::fillOne(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Curve) return cont(prompt(), "Click an edge of a hole in a mesh.");
    const Object* o = in.object ? ctx.doc.find(in.object) : nullptr;
    const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    if (!m || !in.point.IsValid()) return cont(prompt(), "That is not a mesh. Click an edge of a hole in a mesh.");
    const std::vector<MeshHole> holes = meshHoles(*m);
    if (holes.empty()) return cont(prompt(), "This mesh has no holes.");
    const double size = m->BoundingBox().Diagonal().Length();
    const int h = holeNear(holes, in.point, std::max(ctx.doc.absoluteTolerance(), 1e-6 * size));
    if (h < 0) return cont(prompt(), "That edge is not on a hole. Click an edge only one face uses.");
    ON_Mesh mesh(*m);
    const int added = fillMeshHole(mesh, holes[size_t(h)]);
    if (!added) return cont(prompt(), "This hole could not be filled: it crosses itself when laid flat.");
    const bool flip = mesh.IsClosed() && meshSignedVolume(mesh) < 0;  // card 58H
    if (flip) mesh.Flip();
    ctx.doc.replace(in.object, mesh);
    const int left = int(meshHoles(mesh).size());
    std::string msg = "Filled 1 hole (" + count(added, "face", "faces") + " added).";
    if (left) msg += " " + count(left, "hole", "holes") + " left.";
    if (flip) msg += " Closed up with its normals facing in: turned to face out.";
    return {Step::State::Done, {}, msg};
}

Step MeshHoleCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = selectedMeshes(ctx.doc);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    if (m_kind == Kind::Dup) {
        std::vector<ObjectId> made;
        for (ObjectId id : ids) {
            const auto* m = ON_Mesh::Cast(ctx.doc.find(id)->geometry.get());
            for (const MeshHole& h : meshHoles(*m))
                if (const ObjectId c = ctx.doc.add(holeCurve(h))) made.push_back(c);
        }
        if (made.empty()) return {Step::State::Done, {}, "No holes."};
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, count(int(made.size()), "hole boundary", "hole boundaries") + " made."};
    }
    FillHolesResult total;
    for (ObjectId id : ids) {
        ON_Mesh mesh(*ON_Mesh::Cast(ctx.doc.find(id)->geometry.get()));
        const FillHolesResult r = fillMeshHoles(mesh, m_fillOuter);
        total.filled += r.filled, total.faces += r.faces, total.skipped += r.skipped, total.left += r.left;
        // Card 58H: closed up, its normals turned out (a mesh whose faces faced in is a solid inside out).
        if (r.filled && mesh.IsClosed() && meshSignedVolume(mesh) < 0) {
            mesh.Flip();
            ++total.flipped;
        }
        if (r.filled) ctx.doc.replace(id, mesh);
    }
    rememberedFillOuter() = m_fillOuter;
    if (!total.filled && !total.skipped) return {Step::State::Done, {}, "No holes."};
    std::string msg;
    if (total.filled)
        msg = "Filled " + count(total.filled, "hole", "holes") + " (" + count(total.faces, "face", "faces") + " added).";
    if (total.skipped)
        msg += std::string(msg.empty() ? "" : " ") + count(total.skipped, "hole", "holes") +
               " could not be filled: crossing itself when laid flat.";
    if (total.left) msg += " " + count(total.left, "ring", "rings") + " left open.";
    if (total.flipped) msg += " Closed up with its normals facing in: turned to face out.";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn

DN_COMMAND("FillMeshHole", dn::MeshHoleCommand(dn::MeshHoleCommand::Kind::FillOne))
DN_COMMAND("FillMeshHoles", dn::MeshHoleCommand(dn::MeshHoleCommand::Kind::FillAll))
DN_COMMAND("DupMeshHoleBoundary", dn::MeshHoleCommand(dn::MeshHoleCommand::Kind::Dup))
