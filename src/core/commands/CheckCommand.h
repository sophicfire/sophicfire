// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Check (docs/commands/check.md): each object picked, valid or not, and what else is worth knowing about it.

#include "core/Command.h"

namespace dn {

class CheckCommand : public Command {
public:
    const char* name() const override { return "Check"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step report(CommandContext& ctx);
};

}  // namespace dn
