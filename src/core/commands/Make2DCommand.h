// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Make2D: a flat line drawing of the selected objects as a view sees them. See docs/commands/make2d.md.

#include <string>

#include "core/Command.h"

namespace dn {

class Make2DCommand : public Command {
public:
    struct Choice {
        bool fourViews = false;
        bool hidden = false;
        bool tangents = true;
        bool structure = false;
    };
    const char* name() const override { return "Make2D"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);

    bool m_selecting = true;
    Choice m_choice;
};

}  // namespace dn
