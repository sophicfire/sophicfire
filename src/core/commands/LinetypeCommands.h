// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SetLinetype and Togglelinetypedisplay (docs/commands/linetypes.md).

#include <string>

#include "core/Command.h"

namespace dn {

// Gives the selected objects a linetype: one of the document's, or ByLayer.
class SetLinetypeCommand : public Command {
public:
    const char* name() const override { return "SetLinetype"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt(const CommandContext& ctx) const;
    Step apply(CommandContext& ctx, const std::string& choice);
    bool m_selecting = true;
};

// Turns the drawing of linetypes on or off (off: every line solid).
class ToggleLinetypeDisplayCommand : public Command {
public:
    const char* name() const override { return "Togglelinetypedisplay"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
