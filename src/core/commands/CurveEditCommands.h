// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Connect, CloseCrv, SubCrv, ExtractSubCrv, DeleteSubCrv (docs/commands/curve_edit_tools.md).

#include <optional>
#include <string>

#include "core/Command.h"

namespace dn {

class ConnectCommand : public Command {
public:
    const char* name() const override { return "Connect"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    bool m_join = false;
    bool m_natural = false;
    bool m_repeat = false;  // right click: one pair after another until Enter
    int m_done = 0;
    ObjectId m_first = 0;
    ON_3dPoint m_firstAt = ON_3dPoint::UnsetPoint;
};

class CloseCrvCommand : public Command {
public:
    const char* name() const override { return "CloseCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt(const CommandContext& ctx) const;
    Step run(CommandContext& ctx);
    bool m_askGap = false;
};

class SubCrvCommand : public Command {
public:
    enum class Kind { Keep, Extract, Delete };
    explicit SubCrvCommand(Kind k) : m_kind(k) {}
    // (SubCrv's right click, "Copy", copies the piece: ExtractSubCrv.)
    const char* name() const override { return m_kind == Kind::Keep ? "SubCrv" : m_kind == Kind::Extract ? "ExtractSubCrv" : "DeleteSubCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt(const CommandContext& ctx) const;
    Kind m_kind;
    ObjectId m_curve = 0;
    std::optional<ON_3dPoint> m_from;
    bool m_otherWay = false;
};

}  // namespace dn
