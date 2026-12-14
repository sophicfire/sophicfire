// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FillMeshHole, FillMeshHoles, DupMeshHoleBoundary (docs/commands/mesh_holes.md). FillMeshHole: click an edge of a
// hole, that hole is filled. FillMeshHoles: pick meshes, Enter: every hole is filled (the outer boundary of an open
// mesh only with FillOuter=Yes). DupMeshHoleBoundary: pick meshes, Enter: a closed polyline round each ring of naked
// edges, selected. Meshes are changed in place.

#include "core/Command.h"

namespace dn {

class MeshHoleCommand : public Command {
public:
    enum class Kind { FillOne, FillAll, Dup };
    explicit MeshHoleCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    // FillMeshHoles' FillOuter the next run starts from (kept while the program runs; tests reset it).
    static bool& rememberedFillOuter();

private:
    Prompt prompt() const;
    Step fillOne(CommandContext& ctx, const Input& in);
    Step run(CommandContext& ctx);

    Kind m_kind;
    bool m_fillOuter;
};

}  // namespace dn
