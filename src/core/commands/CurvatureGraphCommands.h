// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CurvatureGraph and CurvatureGraphOff (docs/commands/curvature_graph.md).

#include "core/Command.h"

namespace dn {

class CurvatureGraphCommand : public Command {
public:
    const char* name() const override { return "CurvatureGraph"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Ask { Objects, Scale, Density };
    Prompt prompt(const CommandContext& ctx) const;
    Step turnOn(CommandContext& ctx);
    Ask m_ask = Ask::Objects;
};

class CurvatureGraphOffCommand : public Command {
public:
    const char* name() const override { return "CurvatureGraphOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
