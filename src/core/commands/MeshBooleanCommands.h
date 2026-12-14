// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MeshBooleanUnion, MeshBooleanDifference, MeshBooleanIntersection, MeshBooleanSplit (docs/commands/mesh_booleans.md).
// Union: pick meshes, Enter. Difference: the meshes to keep, Enter, then those to take away, Enter. Intersection: the
// first set, Enter, then the second, Enter. Split: the meshes to cut, Enter, then the cutting meshes, Enter: each mesh
// becomes its pieces inside and outside the cutters. Only meshes are picked. Meshes with holes are refused (the one
// being cut by Split may be open). DeleteInput (Yes at first, then as last used): the meshes used go (Split keeps the
// cutters).

#include "core/Command.h"

namespace dn {

class MeshBooleanCommand : public Command {
public:
    enum class Kind { Union, Difference, Intersection, Split };
    explicit MeshBooleanCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    // DeleteInput the next run starts from (kept while the program runs; tests reset it).
    static bool& rememberedDeleteInput();

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx, const std::vector<ObjectId>& second);

    Kind m_kind;
    bool m_deleteInput;
    bool m_second = false;
    std::vector<ObjectId> m_first;
};

}  // namespace dn
