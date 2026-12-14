// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DupEdge, DupBorder, DupFaceBorder (docs/commands/dup_edge.md).

#include <utility>
#include <vector>

#include "core/Command.h"

namespace dn {

// DupEdge: click surface edges (again to drop one), Enter: each becomes a curve.
class DupEdgeCommand : public Command {
public:
    const char* name() const override { return "DupEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    std::vector<std::pair<ObjectId, int>> m_edges;
};

// DupBorder: the naked edges of the chosen surfaces and polysurfaces, joined into loops.
class DupBorderCommand : public Command {
public:
    const char* name() const override { return "DupBorder"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step make(CommandContext& ctx);
};

// DupFaceBorder: click faces (or choose single surfaces first), Enter: each face's boundary loops.
class DupFaceBorderCommand : public Command {
public:
    const char* name() const override { return "DupFaceBorder"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Step make(CommandContext& ctx);
    std::vector<std::pair<ObjectId, int>> m_faces;
};

}  // namespace dn
