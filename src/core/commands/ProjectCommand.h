// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Project (docs/commands/project.md): curves onto surfaces along the view's construction-plane normal;
// "Loose" (the right click) moves the control points onto a surface instead.

#include <vector>

#include "core/Command.h"

namespace dn {

class ProjectCommand : public Command {
public:
    const char* name() const override { return "Project"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Stage { Curves, Targets };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const;
    bool option(const std::string& typed);
    Step make(CommandContext& ctx);

    Stage m_stage = Stage::Curves;
    std::vector<ObjectId> m_curves;
    bool m_deleteInput = false;
    bool m_loose = false;
};

}  // namespace dn
