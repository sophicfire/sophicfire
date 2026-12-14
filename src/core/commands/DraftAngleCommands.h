// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DraftAngleAnalysis, DraftAngleAnalysisOff (docs/commands/draft_angle.md).

#include "core/Command.h"

namespace dn {

class DraftAngleAnalysisCommand : public Command {
public:
    const char* name() const override { return "DraftAngleAnalysis"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Ask { Objects, Min, Max, PickStart, PickEnd };
    enum class Mode { CPlaneZ = 0, WorldZ = 1, Pick = 2 };
    Prompt prompt() const;
    ON_3dVector direction(const CommandContext& ctx) const;
    Step turnOn(CommandContext& ctx);
    void keep() const;  // the options remembered for next time
    Ask m_ask = Ask::Objects;
    Mode m_mode = Mode::CPlaneZ;
    bool m_flip = false;
    double m_min = 0, m_max = 3;
    ON_3dPoint m_pickStart;
    ON_3dVector m_picked = ON_3dVector::ZAxis;
};

class DraftAngleAnalysisOffCommand : public Command {
public:
    const char* name() const override { return "DraftAngleAnalysisOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
