// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Intersect: curves where the selected surfaces meet, and how many points where curves meet them or
// each other. See docs/commands/boolean.md (step one).

#include "core/Command.h"

namespace dn {

class IntersectCommand : public Command {
public:
    const char* name() const override { return "Intersect"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn
