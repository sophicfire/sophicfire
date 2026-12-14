// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// View commands (docs/commands/view_navigation.md): UndoView, RedoView, Zoom (Window, Dynamic, Target, Factor), SetView,
// Plan, 4View, MaxViewport, RotateView, RotateCamera, Pan. They ask the window to change the active viewport
// (CommandContext::viewAction); none changes the model, so none is an undo step.

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

// One action at once (UndoView, Plan, 4View, MaxViewport; RotateView, Pan and the like wait for a drag in the view).
class ViewActionCommand : public Command {
public:
    ViewActionCommand(std::string name, std::string op, std::string done) : m_name(std::move(name)), m_op(std::move(op)), m_done(std::move(done)) {}
    const char* name() const override { return m_name.c_str(); }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    std::string m_name, m_op, m_done;
};

// A choice first (Zoom: Window, Dynamic, Target, Factor, Extents; SetView: the views; RotateCamera: the directions),
// unless the button or menu gave it; Factor then asks for the number.
class ViewChoiceCommand : public Command {
public:
    enum class Kind { Zoom, ZoomFactor, SetView, RotateCamera };
    ViewChoiceCommand(std::string name, Kind kind) : m_name(std::move(name)), m_kind(kind) {}
    const char* name() const override { return m_name.c_str(); }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step choose(CommandContext& ctx, const std::string& choice);
    std::string m_name;
    Kind m_kind;
    bool m_askFactor = false;
    std::string m_said;  // card 58F: SetView's "World" or "CPlane" typed as a word of its own, waiting for the view's name
};

}  // namespace dn
