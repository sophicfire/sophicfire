// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Hatch: closed planar curves filled with a pattern. See docs/commands/hatch.md.

#include <string>

#include "core/Command.h"

namespace dn {

class HatchCommand : public Command {
public:
    const char* name() const override { return "Hatch"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Stage { Select, Options, Pattern, Scale, Rotation };
    Prompt prompt() const;
    Step make(CommandContext& ctx);

    Stage m_stage = Stage::Select;
};

}  // namespace dn
