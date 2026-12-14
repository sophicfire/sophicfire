// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtractSrf (docs/commands/extract_srf.md): click faces of polysurfaces, Enter: they come out as surfaces.

#include <utility>
#include <vector>

#include "core/Command.h"

namespace dn {

class ExtractSrfCommand : public Command {
public:
    const char* name() const override { return "ExtractSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step make(CommandContext& ctx);
    std::vector<std::pair<ObjectId, int>> m_faces;
    bool m_copy = false;
};

}  // namespace dn
