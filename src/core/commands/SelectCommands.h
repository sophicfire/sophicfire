// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Selection commands and Delete. See docs/commands/select_delete.md.

#include "core/Command.h"

namespace dn {

// SelAll, SelNone, Invert, Cancel: finish at once, change only the selection (no undo step).
class SelectionCommand : public Command {
public:
    enum class Kind { All, None, Invert, Cancel };
    explicit SelectionCommand(Kind k) : m_kind(k) {}
    const char* name() const override;
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    Kind m_kind;
};

// Delete: removes the selected objects; asks for objects when nothing is selected.
class DeleteCommand : public Command {
public:
    const char* name() const override { return "Delete"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step deleteSelected(CommandContext& ctx);
    Step deleteFaces(CommandContext& ctx);
    Step deletePoints(CommandContext& ctx);
};

// ZoomSelected / ZoomAllSelected: asks for objects when nothing is selected; the viewports then zoom to
// the selection (the app does that when the command finishes). Changes nothing in the document.
class ZoomSelectedCommand : public Command {
public:
    explicit ZoomSelectedCommand(bool all) : m_all(all) {}
    const char* name() const override { return m_all ? "ZoomAllSelected" : "ZoomSelected"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    bool m_all;
};

}  // namespace dn
