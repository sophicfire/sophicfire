// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ShowEnds, CheckNewObjects, ClearAnalysisMeshes (docs/commands/analyze_small_tools.md); InvertandHide is a
// VisibilityCommand.

#include <optional>

#include "core/Command.h"
#include "core/ShowEdges.h"

namespace dn {

class ShowEndsCommand : public Command {
public:
    const char* name() const override { return "ShowEnds"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step show(CommandContext& ctx);
    std::optional<CurveEndReport> m_report;
    int m_zoom = -1;
    std::vector<ObjectId> m_ids;  // card draw_partials_finish: the curves, kept shown after Enter until ShowEndsOff
};

class CheckNewObjectsCommand : public Command {
public:
    const char* name() const override { return "CheckNewObjects"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

class ClearAnalysisMeshesCommand : public Command {
public:
    const char* name() const override { return "ClearAnalysisMeshes"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
