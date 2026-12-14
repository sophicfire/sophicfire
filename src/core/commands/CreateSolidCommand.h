// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CreateSolid (docs/commands/create_solid.md).

#include "core/Command.h"

namespace dn {

class CreateSolidCommand : public Command {
public:
    const char* name() const override { return "CreateSolid"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    bool m_deleteInput = true;
};

}  // namespace dn
