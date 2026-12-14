// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RailRevolve (docs/commands/rail_revolve.md): pick the profile, the rail, the axis.

#include "core/Command.h"

namespace dn {

class RailRevolveCommand : public Command {
public:
    const char* name() const override { return "RailRevolve"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Profile, Rail, AxisStart, AxisEnd };
    Prompt prompt() const;
    Stage m_stage = Stage::Profile;
    ObjectId m_profile = 0, m_rail = 0;
    ON_3dPoint m_axisStart = ON_3dPoint::UnsetPoint;
    bool m_scaleHeight = false;
};

}  // namespace dn
