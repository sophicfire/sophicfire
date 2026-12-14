// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TweenCurves (docs/commands/tween_curves.md): pick two curves, curves spread evenly between them.

#include "core/Command.h"
#include "core/Tween.h"

namespace dn {

class TweenCurvesCommand : public Command {
public:
    TweenCurvesCommand();
    const char* name() const override { return "TweenCurves"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Confirm, Number };
    Prompt prompt() const;
    std::string refresh(const CommandContext& ctx);

    Stage m_stage = Stage::First, m_back = Stage::First;
    int m_asking = 0;  // 1: Number, 2: SampleNumber
    ObjectId m_a = 0, m_b = 0;
    // As last time curves were made (kept only then).
    int m_count, m_samples;
    TweenMatch m_match;
    TweenResult m_result;
};

}  // namespace dn
