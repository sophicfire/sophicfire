// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Move X+ / X- ... and Compress / Expand along X, Y, Z (docs/commands/axis_nudges.md): one click moves the selected
// objects or control points one step along an axis of the construction plane or of the world, or scales them one step
// along it; StepSize sets the two steps.

#include <functional>

#include "core/Command.h"

namespace dn {

// The steps the nudges use: a distance in model units, and a scale step in percent (Expand scales by 1 + p,
// Compress by 1 / (1 + p), so one undoes the other).
struct NudgeSteps {
    double distance = 1;
    double percent = 10;
};
NudgeSteps& nudgeSteps();
// Called when StepSize changes the steps (the window keeps them on this Mac).
std::function<void(const NudgeSteps&)>& onNudgeStepsChanged();

class AxisNudgeCommand : public Command {
public:
    enum class Kind { Move, Compress, Expand };
    // axis: 0 x, 1 y, 2 z; negative: towards minus (Move only); world: the world's axes, not the construction plane's.
    AxisNudgeCommand(Kind kind, int axis, bool negative, bool world, const char* name)
        : m_kind(kind), m_axis(axis), m_negative(negative), m_world(world), m_name(name)
    {
    }
    const char* name() const override { return m_name; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    Kind m_kind;
    int m_axis;
    bool m_negative, m_world;
    const char* m_name;
};

class StepSizeCommand : public Command {
public:
    const char* name() const override { return "StepSize"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step finish();
    int m_stage = 0;  // 0: the distance, 1: the scale step
    NudgeSteps m_steps;
};

}  // namespace dn
