// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshCleanupCommands.h"

#include <vector>

#include "core/MeshCleanup.h"

namespace dn {

namespace {

std::vector<ObjectId> selectedMeshes(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (ON_Mesh::Cast(o->geometry.get())) ids.push_back(id);
    return ids;
}

std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

const char* MeshCleanupCommand::name() const
{
    switch (m_kind) {
    case Kind::Triangulate: return "TriangulateMesh";
    case Kind::TriangulateNonPlanar: return "TriangulateNonPlanarQuads";
    case Kind::SplitDisjoint: return "SplitDisjointMesh";
    case Kind::CullDegenerate: return "CullDegenerateMeshFaces";
    }
    return "";
}

Prompt MeshCleanupCommand::prompt() const
{
    Prompt p;
    switch (m_kind) {
    case Kind::Triangulate: p.text = "Select meshes to triangulate. Press Enter when done"; break;
    case Kind::TriangulateNonPlanar: p.text = "Select meshes to triangulate non-planar quads. Press Enter when done"; break;
    case Kind::SplitDisjoint: p.text = "Select meshes to split into pieces. Press Enter when done"; break;
    case Kind::CullDegenerate: p.text = "Select meshes to cull degenerate faces. Press Enter when done"; break;
    }
    p.selectObjects = true;
    return p;
}

Step MeshCleanupCommand::start(CommandContext& ctx, const std::string&)
{
    if (!selectedMeshes(ctx.doc).empty()) return run(ctx);
    return {Step::State::Continue, prompt(), {}};
}

Step MeshCleanupCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter)
        return {Step::State::Continue, prompt(), "Select meshes in a viewport, then press Enter."};
    if (selectedMeshes(ctx.doc).empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    return run(ctx);
}

Step MeshCleanupCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = selectedMeshes(ctx.doc);
    if (ids.empty()) return {Step::State::Cancelled, {}, "No meshes selected."};
    const double tol = ctx.doc.absoluteTolerance();
    long cut = 0, pieces = 0, split = 0;
    CullResult culled;
    std::vector<ObjectId> made;
    for (ObjectId id : ids) {
        const Object o = *ctx.doc.find(id);
        ON_Mesh mesh(*ON_Mesh::Cast(o.geometry.get()));
        switch (m_kind) {
        case Kind::Triangulate:
        case Kind::TriangulateNonPlanar:
            if (const int n = triangulateMesh(mesh, m_kind == Kind::TriangulateNonPlanar, tol)) {
                cut += n;
                ctx.doc.replace(id, mesh);
            }
            break;
        case Kind::SplitDisjoint: {
            const std::vector<ON_Mesh> parts = splitDisjointMesh(mesh);
            if (parts.size() < 2) break;
            ++split;
            pieces += long(parts.size());
            ctx.doc.replace(id, parts[0]);
            made.push_back(id);
            for (size_t i = 1; i < parts.size(); ++i)
                if (const ObjectId c = ctx.doc.add(parts[i], o.layer, &o.frame)) {
                    ctx.doc.copyAttributes(c, o.linetype, o.name, o.color);
                    made.push_back(c);
                }
            break;
        }
        case Kind::CullDegenerate: {
            const CullResult r = cullDegenerateMeshFaces(mesh, tol);
            if (!r.removed && !r.toTriangles && !r.vertices) break;
            culled.removed += r.removed, culled.toTriangles += r.toTriangles, culled.vertices += r.vertices;
            ctx.doc.replace(id, mesh);
            break;
        }
        }
    }
    std::string msg;
    switch (m_kind) {
    case Kind::Triangulate:
        msg = cut ? count(cut, "quad", "quads") + " cut into triangles." : "No quads: the meshes are triangles already.";
        break;
    case Kind::TriangulateNonPlanar:
        msg = cut ? count(cut, "non-planar quad", "non-planar quads") + " cut into triangles." : "No non-planar quads.";
        break;
    case Kind::SplitDisjoint:
        if (!split) msg = ids.size() == 1 ? "The mesh is one piece: nothing to split." : "Each mesh is one piece: nothing to split.";
        else {
            msg = "Split into " + count(pieces, "mesh", "meshes") + ".";
            ctx.doc.setSelection(made);
        }
        break;
    case Kind::CullDegenerate:
        if (!culled.removed && !culled.toTriangles && !culled.vertices) msg = "No degenerate faces.";
        else
            msg = count(culled.removed, "degenerate face", "degenerate faces") + " deleted, " +
                  count(culled.toTriangles, "quad", "quads") + " made triangles, " +
                  count(culled.vertices, "unused vertex", "unused vertices") + " deleted.";
        break;
    }
    return {Step::State::Done, {}, msg};
}

}  // namespace dn

DN_COMMAND("TriangulateMesh", dn::MeshCleanupCommand(dn::MeshCleanupCommand::Kind::Triangulate))
DN_COMMAND("TriangulateNonPlanarQuads", dn::MeshCleanupCommand(dn::MeshCleanupCommand::Kind::TriangulateNonPlanar))
DN_COMMAND("SplitDisjointMesh", dn::MeshCleanupCommand(dn::MeshCleanupCommand::Kind::SplitDisjoint))
DN_COMMAND("CullDegenerateMeshFaces", dn::MeshCleanupCommand(dn::MeshCleanupCommand::Kind::CullDegenerate))
