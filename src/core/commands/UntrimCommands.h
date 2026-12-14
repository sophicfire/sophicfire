// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Untrim, UntrimHoles, UntrimAllHoles, UntrimBorder, UntrimAll (docs/commands/untrim.md).

#include <string>

#include "core/Command.h"

namespace dn {

class UntrimCommand : public Command {
public:
    enum class Kind { Untrim, Holes, AllHoles, Border, All };
    explicit UntrimCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step allHoles(CommandContext& ctx);
    Kind m_kind;
    bool m_keep = false;  // KeepTrimObjects, this run's
    bool m_detach = false;  // run as Detach (KeepTrimObjects given): not remembered
    int m_done = 0;
};

}  // namespace dn
