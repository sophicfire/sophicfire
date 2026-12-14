// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Flow (docs/commands/flow.md): objects from a base curve onto a target curve.

#include <memory>
#include <vector>

#include "core/Command.h"

class ON_Curve;

namespace dn {

class FlowCommand : public Command {
public:
    const char* name() const override { return "Flow"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Base, LineStart, LineEnd, Target };
    Prompt prompt() const;
    Step apply(CommandContext& ctx, const ON_Curve& target, bool targetFromEnd);

    Stage m_stage = Stage::Select;
    bool m_copy = false, m_rigid = false, m_stretch = false;
    std::vector<ObjectId> m_objects;
    std::shared_ptr<const ON_Curve> m_base;
    bool m_baseFromEnd = false;
    ON_3dPoint m_lineStart = ON_3dPoint::UnsetPoint;
    ON_Plane m_plane;
};

}  // namespace dn
