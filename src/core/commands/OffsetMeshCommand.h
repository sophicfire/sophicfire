// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetMesh (docs/commands/offset_mesh.md): pick meshes, Enter; the distance and options; the offset is added beside
// the mesh (Solid=No) or replaces it as a closed solid (Solid=Yes).

#include "core/Command.h"

namespace dn {

class OffsetMeshCommand : public Command {
public:
    const char* name() const override { return "OffsetMesh"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    struct Remembered {
        double distance = 1;
        bool solid = false;
        bool bothSides = false;
    };
    static Remembered& remembered();

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);

    Remembered m_values = remembered();
    bool m_flip = false;
    bool m_asking = false;  // the meshes are picked: asking the distance
};

}  // namespace dn
