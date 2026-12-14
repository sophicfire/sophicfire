// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// GCon and EdgeContinuity (docs/commands/continuity_check.md): how smoothly two curves meet at an end and two faces
// along an edge, in numbers and drawn until Enter.

#include <optional>

#include "core/Command.h"
#include "core/Continuity.h"
#include "core/CurveDeviation.h"

namespace dn {

class GConCommand : public Command {
public:
    const char* name() const override { return "GCon"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    ObjectId m_a = 0;
    bool m_aEnd = false;
    std::optional<CurveEndComparison> m_result;
};

class EdgeContinuityCommand : public Command {
public:
    enum class Show { Position, Tangency, Curvature };
    const char* name() const override { return "EdgeContinuity"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Shown, Scale, Density };
    Prompt prompt() const;
    Step measure(CommandContext& ctx);
    std::string summary(const CommandContext& ctx) const;
    Stage m_stage = Stage::First;
    ObjectId m_a = 0, m_b = 0;
    int m_ta = -1, m_tb = -1;  // trims
    std::optional<EdgeComparison> m_result;
    ContinuityLimits m_limits;
};

// CrvDeviation (docs/commands/crv_deviation.md): how far apart two curves are, the largest and smallest marked.
class CrvDeviationCommand : public Command {
public:
    const char* name() const override { return "CrvDeviation"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step measure(CommandContext& ctx);
    std::optional<CurveDeviation> m_result;
    bool m_hair = false;  // the Hair option; kept for next time when the command finishes
};

}  // namespace dn
