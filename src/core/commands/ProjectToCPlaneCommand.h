// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ProjectToCPlane (docs/commands/project_to_cplane.md).

#include "core/Command.h"

namespace dn {

class ProjectToCPlaneCommand : public Command {
public:
    const char* name() const override { return "ProjectToCPlane"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step press(CommandContext& ctx);
    bool m_delete = true;
};

}  // namespace dn
