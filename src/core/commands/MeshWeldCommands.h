// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Weld, Unweld, UnifyMeshNormals, RebuildMeshNormals (docs/commands/mesh_weld.md): pick meshes, then (Weld, Unweld)
// an angle; each mesh is changed in place.

#include "core/Command.h"

namespace dn {

class MeshWeldCommand : public Command {
public:
    enum class Kind { Weld, Unweld, Unify, Rebuild };
    explicit MeshWeldCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    // The angles and ModifyNormals the next run starts from (kept while the program runs; tests reset them).
    static double& rememberedAngle(Kind kind);
    static bool& rememberedModifyNormals();

private:
    Prompt selectPrompt() const;
    Prompt anglePrompt() const;
    Step picked(CommandContext& ctx);  // the meshes are chosen
    Step run(CommandContext& ctx);

    Kind m_kind;
    bool m_asking = false;  // asking for the angle
    double m_angle;
    bool m_modifyNormals;
};

}  // namespace dn
