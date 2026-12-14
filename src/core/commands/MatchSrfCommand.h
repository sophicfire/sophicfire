// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MatchSrf (docs/commands/match_srf.md): pick the edge to change and the edge to match.

#include <memory>
#include <vector>

#include "core/Blend.h"
#include "core/Command.h"

namespace dn {

class MatchSrfCommand : public Command {
public:
    MatchSrfCommand();
    const char* name() const override { return "MatchSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Edge, Target, Confirm };
    Prompt prompt() const;
    std::string refresh(const CommandContext& ctx);
    Step matchedSoFar() const;  // Multiple Matches: done, with how many

    Stage m_stage = Stage::Edge;
    ObjectId m_object = 0, m_targetObject = 0;
    int m_edge = -1, m_targetEdge = -1;
    Continuity m_continuity;
    std::unique_ptr<ON_Brep> m_result;
    int m_added = 0;
    bool m_multiple = false;  // Multiple Matches (card B-A)
    int m_matched = 0;
    std::vector<std::vector<ON_3dPoint>> m_wire;
};

}  // namespace dn
