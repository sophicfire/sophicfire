// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Stepping through control points and hiding them (docs/commands/point_stepping.md): NextU, PrevU, NextV, PrevV, their
// AddNext / AddPrev forms, and HidePt, ShowPt, InvertPt. Only the selection and what is shown change: nothing goes into
// the undo history.

#include "core/Command.h"

namespace dn {

class StepPointsCommand : public Command {
public:
    // dir 0 U, 1 V; step +1 next, -1 previous; add: keep the points selected now and add the next ones.
    StepPointsCommand(int dir, int step, bool add, const char* name) : m_dir(dir), m_step(step), m_add(add), m_name(name) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    int m_dir, m_step;
    bool m_add;
    const char* m_name;
};

class PointVisibilityCommand : public Command {
public:
    enum class Kind { Hide, Show, Invert };
    explicit PointVisibilityCommand(Kind kind) : m_kind(kind) {}
    const char* name() const override { return m_kind == Kind::Hide ? "HidePt" : m_kind == Kind::Show ? "ShowPt" : "InvertPt"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    Kind m_kind;
};

}  // namespace dn
