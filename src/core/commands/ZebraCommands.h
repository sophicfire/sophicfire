// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Zebra and ZebraOff (docs/commands/zebra.md).

#include "core/Command.h"

namespace dn {

class ZebraCommand : public Command {
public:
    const char* name() const override { return "Zebra"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt(const CommandContext& ctx) const;
    Step turnOn(CommandContext& ctx);
};

class ZebraOffCommand : public Command {
public:
    const char* name() const override { return "ZebraOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
