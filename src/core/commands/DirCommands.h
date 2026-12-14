// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Dir, Flip, ShowDir, ShowDirOff (docs/commands/dir.md).

#include <vector>

#include "core/Command.h"

namespace dn {

// Dir: shows which way the chosen curves run and surfaces face; a click on one turns it round.
class DirCommand : public Command {
public:
    const char* name() const override { return "Dir"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    void take(const CommandContext& ctx);
    std::vector<ObjectId> m_objects;
    bool m_selecting = true;
};

// Flip: turns the chosen curves and surfaces round (solids are left as they are).
class FlipCommand : public Command {
public:
    const char* name() const override { return "Flip"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step flip(CommandContext& ctx);
};

// ShowDir: the chosen objects keep showing their direction. ShowDirOff: none do.
class ShowDirCommand : public Command {
public:
    const char* name() const override { return "ShowDir"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
};

class ShowDirOffCommand : public Command {
public:
    const char* name() const override { return "ShowDirOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
