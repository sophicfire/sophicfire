// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PointsOn and PointsOff: show and hide curves' control points. See docs/commands/points_on.md.

#include "core/Command.h"

namespace dn {

class PointsOnCommand : public Command {
public:
    const char* name() const override { return "PointsOn"; }
    bool recordsUndo() const override { return false; }  // showing points changes no geometry
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step turnOn(CommandContext& ctx);
};

// SolidPtOn (docs/commands/solid_pt_on.md): a flat-faced solid's corners shown as points to drag and transform.
class SolidPtOnCommand : public Command {
public:
    const char* name() const override { return "SolidPtOn"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step turnOn(CommandContext& ctx);
};

class PointsOffCommand : public Command {
public:
    const char* name() const override { return "PointsOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

// SelU, SelV, SelUV (docs/commands/sel_u_v.md): the selected control points grow to their whole rows,
// columns, or both.
class SelectPointLinesCommand : public Command {
public:
    SelectPointLinesCommand(bool alongU, bool alongV) : m_u(alongU), m_v(alongV) {}
    const char* name() const override { return m_u && m_v ? "SelUV" : m_u ? "SelU" : "SelV"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }

private:
    bool m_u, m_v;
};

}  // namespace dn
