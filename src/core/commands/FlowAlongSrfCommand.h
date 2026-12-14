// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FlowAlongSrf (docs/commands/flow_along_srf.md): objects from a base surface onto a target surface.

#include <vector>

#include "core/Command.h"

namespace dn {

class FlowAlongSrfCommand : public Command {
public:
    const char* name() const override { return "FlowAlongSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Base, Target };
    Prompt prompt() const;

    Stage m_stage = Stage::Select;
    bool m_copy = false, m_rigid = false, m_constrain = false;
    std::vector<ObjectId> m_objects;
    ObjectId m_baseObject = 0;
    int m_baseFace = -1, m_baseCorner = 0;
};

}  // namespace dn
