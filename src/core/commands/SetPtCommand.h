// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SetPt (docs/commands/set_pt.md).

#include <vector>

#include "core/Command.h"
#include "core/SetPt.h"

namespace dn {

class SetPtCommand : public Command {
public:
    const char* name() const override { return "SetPt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step take(CommandContext& ctx);
    Step finish(CommandContext& ctx, const ON_3dPoint& target);
    ON_Plane frame(const CommandContext& ctx) const;
    bool m_choosing = false;
    SetPtAxes m_axes;  // this run's options (remembered for the next run once it is done)
    bool m_cplane = false;
    std::vector<ObjectId> m_targets;
};

}  // namespace dn
