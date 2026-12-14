// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Hide, Show, ShowSelected, HideSwap, Isolate, Unisolate, InvertandHide (docs/commands/analyze_small_tools.md), Lock, Unlock, UnlockSelected: objects' own
// hidden and locked states. See docs/commands/hide_lock.md.

#include "core/Command.h"

namespace dn {

class VisibilityCommand : public Command {
public:
    enum class Kind { Hide, Show, ShowSelected, HideSwap, Isolate, Unisolate, Lock, Unlock, UnlockSelected, InvertAndHide };
    explicit VisibilityCommand(Kind k) : m_kind(k) {}
    ~VisibilityCommand() override;
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step apply(CommandContext& ctx);  // on the selection (Hide, Isolate, Lock; the picks of the *Selected ones)
    Kind m_kind;
    Document* m_revealing = nullptr;  // set while hidden or locked objects are shown for picking
    std::string m_set;                // Hide A / Show A (card B-A): the set's letter; empty for plain Hide / Show
};

}  // namespace dn
