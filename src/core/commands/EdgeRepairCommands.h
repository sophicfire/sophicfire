// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Edge repair (docs/commands/edge_repair.md): RebuildEdges, ExtractBadSrf, MergeAllEdges (objects chosen, Enter);
// SplitEdge, MergeEdge, JoinEdge (edges picked).

#include "core/Command.h"
#include "core/EdgeRepair.h"

namespace dn {

// RebuildEdges, ExtractBadSrf, MergeAllEdges: choose polysurfaces (or have them chosen), Enter.
class EdgeObjectsCommand : public Command {
public:
    enum class Kind { RebuildEdges, ExtractBadSrf, MergeAllEdges };
    explicit EdgeObjectsCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
    Kind m_kind;
};

class SplitEdgeCommand : public Command {
public:
    const char* name() const override { return "SplitEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    ObjectId m_object = 0;
    int m_edge = -1;
};

class MergeEdgeCommand : public Command {
public:
    const char* name() const override { return "MergeEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
};

class JoinEdgeCommand : public Command {
public:
    const char* name() const override { return "JoinEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Confirm };
    Prompt prompt() const;
    Step join(CommandContext& ctx);
    Stage m_stage = Stage::First;
    ObjectId m_a = 0, m_b = 0;
    int m_ea = -1, m_eb = -1;
    double m_gap = 0;
};

}  // namespace dn
