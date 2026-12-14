// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TriangulateMesh, TriangulateNonPlanarQuads, SplitDisjointMesh, CullDegenerateMeshFaces (docs/commands/mesh_cleanup.md):
// pick meshes (those picked already are taken at once), Enter; each is changed in place (SplitDisjointMesh: it becomes
// one object per piece, each with its layer, colour, name and linetype).

#include "core/Command.h"

namespace dn {

class MeshCleanupCommand : public Command {
public:
    enum class Kind { Triangulate, TriangulateNonPlanar, SplitDisjoint, CullDegenerate };
    explicit MeshCleanupCommand(Kind kind) : m_kind(kind) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);

    Kind m_kind;
};

}  // namespace dn
