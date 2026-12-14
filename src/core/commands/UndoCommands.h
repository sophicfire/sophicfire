// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Undo and Redo: finish at once; they move through the document's undo history.

#include "core/Command.h"

namespace dn {

class UndoCommand : public Command {
public:
    const char* name() const override { return "Undo"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const std::string what = ctx.doc.undoName();
        if (!ctx.doc.undo()) return {Step::State::Done, {}, "Nothing to undo."};
        return {Step::State::Done, {}, "Undo " + what};
    }
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

class RedoCommand : public Command {
public:
    const char* name() const override { return "Redo"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const std::string what = ctx.doc.redoName();
        if (!ctx.doc.redo()) return {Step::State::Done, {}, "Nothing to redo."};
        return {Step::State::Done, {}, "Redo " + what};
    }
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
