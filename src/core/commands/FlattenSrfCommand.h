// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FlattenSrf (docs/commands/flatten_srf.md): pick an edge of a surface, then another, then the spacing of the points
// along them (Enter: the one shown). The flat outline of the strip between them is laid beside the object.

#include <utility>
#include <vector>

#include "core/Command.h"

namespace dn {

class FlattenSrfCommand : public Command {
public:
    const char* name() const override { return "FlattenSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    std::vector<std::pair<ObjectId, int>> m_edges;  // the edges picked (object, edge)
    double m_spacing = 0;                           // offered at the third prompt
};

}  // namespace dn
