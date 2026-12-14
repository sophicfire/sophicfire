// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cap: fill the planar openings of surfaces. See docs/commands/cap.md.

#include "core/Command.h"

namespace dn {

class CapCommand : public Command {
public:
    const char* name() const override { return "Cap"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn
