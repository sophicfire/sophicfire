// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ThicknessAnalysis, ThicknessAnalysisOff (docs/commands/thickness.md).

#include "core/Command.h"

namespace dn {

class ThicknessAnalysisCommand : public Command {
public:
    const char* name() const override { return "ThicknessAnalysis"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Ask { Objects, Min, Max };
    Prompt prompt() const;
    Step turnOn(CommandContext& ctx);
    std::string summary(const CommandContext& ctx) const;
    Ask m_ask = Ask::Objects;
    double m_min = 1, m_max = 5;
    bool m_auto = false;  // AutoRange asked for: the range from the objects when they are turned on
};

class ThicknessAnalysisOffCommand : public Command {
public:
    const char* name() const override { return "ThicknessAnalysisOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
