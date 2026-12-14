// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Match (docs/commands/match_crv.md): pick the curve end to change and the curve or edge end to match it to.

#include <memory>

#include "core/Command.h"
#include "core/MatchCrv.h"

namespace dn {

class MatchCrvCommand : public Command {
public:
    MatchCrvCommand();
    const char* name() const override { return "Match"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Curve, Target, Confirm };
    Prompt prompt() const;
    std::string refresh(const CommandContext& ctx);
    const ON_Curve* target(const CommandContext& ctx) const;

    Stage m_stage = Stage::Curve;
    ObjectId m_object = 0, m_targetObject = 0;
    int m_targetEdge = -1;  // -1: the target is a curve object
    bool m_atEnd = true, m_targetAtEnd = true;
    // As last time a match was made (kept only then).
    Continuity m_continuity;
    Preserve m_preserve;
    bool m_average, m_join;
    MatchResult m_result, m_other;  // m_other: the target changed too (Average)
};

}  // namespace dn
