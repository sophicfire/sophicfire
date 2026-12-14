// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CutPlane and PlaneThroughPt (docs/commands/cut_plane_through_pt.md).

#include <vector>

#include "core/Command.h"

namespace dn {

class CutPlaneCommand : public Command {
public:
    const char* name() const override { return "CutPlane"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Start, End };
    Prompt prompt() const;
    Stage m_stage = Stage::Select;
    ON_BoundingBox m_box;
    ON_3dPoint m_start = ON_3dPoint::UnsetPoint;
};

class PlaneThroughPtCommand : public Command {
public:
    const char* name() const override { return "PlaneThroughPt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn
