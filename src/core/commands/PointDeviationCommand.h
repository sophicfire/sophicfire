// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PointDeviation (docs/commands/point_deviation.md): objects to measure to, then points; each point coloured by how far
// it lies from them, until Enter.

#include <vector>

#include "core/Command.h"
#include "core/PointDeviation.h"

namespace dn {

class PointDeviationCommand : public Command {
public:
    const char* name() const override { return "PointDeviation"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Targets, Points, Shown };
    enum class Ask { None, Good, Bad, Ignore };
    enum class Lines { Bad = 0, All = 1, None = 2 };
    Prompt prompt() const;
    Step measure(CommandContext& ctx);
    std::string summary(const CommandContext& ctx) const;
    void keep() const;
    Stage m_stage = Stage::Targets;
    Ask m_ask = Ask::None;
    std::vector<ObjectId> m_targets;
    std::vector<PointDistance> m_found;
    double m_good = 0.01, m_bad = 0.1, m_ignore = 0;
    Lines m_lines = Lines::Bad;
};

}  // namespace dn
