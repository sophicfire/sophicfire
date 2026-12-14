// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DivideAlongCreases (docs/commands/divide_along_creases.md): select surfaces and polysurfaces (or chosen first), Enter.
// Option SplitAtTangents. The right-click button starts it with "split at tangents": Yes for that run only.

#include <vector>

#include "core/Command.h"

namespace dn {

class DivideCreasesCommand : public Command {
public:
    const char* name() const override { return "DivideAlongCreases"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    bool m_atTangents = false;
    bool m_once = false;  // started with "split at tangents": not remembered
};

}  // namespace dn
