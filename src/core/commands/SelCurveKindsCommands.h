// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SelLine, SelPolyline, SelSmall, SelVisible, SelSelfIntersectingCrv (docs/commands/sel_curve_kinds.md): each adds
// what it finds to the selection (hidden and locked objects are passed over); none is an undo step.

#include "core/Command.h"

namespace dn {

class SelCurveKindCommand : public Command {
public:
    enum class Kind { Line, Polyline, Visible, SelfIntersecting };
    explicit SelCurveKindCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    Kind m_kind;
};

// SelSmall: objects whose bounding box's diagonal is shorter than the size asked (a hundred times the document's
// tolerance at first, then the last size used).
class SelSmallCommand : public Command {
public:
    const char* name() const override { return "SelSmall"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt(const CommandContext& ctx) const;
    Step select(CommandContext& ctx, double size);
};

}  // namespace dn
