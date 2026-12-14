// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Text (right click: Single line), Leader, Dot, and EditText (what a double click on one of them runs). See
// docs/commands/text_leader_dot.md.

#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class TextCommand : public Command {
public:
    explicit TextCommand(bool singleLine = false) : m_singleLine(singleLine) {}
    const char* name() const override { return "Text"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step make(CommandContext& ctx, const std::string& text, double height);

    bool m_singleLine;
    std::optional<ON_3dPoint> m_at;
    ON_Plane m_plane = ON_xy_plane;
};

class LeaderCommand : public Command {
public:
    const char* name() const override { return "Leader"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;

    std::vector<ON_3dPoint> m_points;
    bool m_words = false;  // the points are given: now the text
    ON_Plane m_plane = ON_xy_plane;
};

class DotCommand : public Command {
public:
    const char* name() const override { return "Dot"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;

    std::optional<ON_3dPoint> m_at;
};

// Changes the words of a text, leader or dot: the one named by id in `args`, or the one selected. With the text window
// (CommandContext::askAnnotation) the words are changed there, otherwise typed on the command line.
class EditTextCommand : public Command {
public:
    const char* name() const override { return "EditText"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step change(CommandContext& ctx, const std::string& text, double height);

    ObjectId m_id = 0;
};

}  // namespace dn
