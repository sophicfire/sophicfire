// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CurvatureAnalysis and CurvatureAnalysisOff (docs/commands/curvature_analysis.md).

#include "core/Command.h"

namespace dn {

class CurvatureAnalysisCommand : public Command {
public:
    const char* name() const override { return "CurvatureAnalysis"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Ask { Objects, Min, Max };
    Prompt prompt(const CommandContext& ctx) const;
    Step turnOn(CommandContext& ctx);
    Ask m_ask = Ask::Objects;
    double m_min = 0;
};

class CurvatureAnalysisOffCommand : public Command {
public:
    const char* name() const override { return "CurvatureAnalysisOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

// Works the colour range out again from the objects shown, unless the user typed one. The line for the history.
std::string refreshCurvatureRange(Document& doc);

}  // namespace dn
