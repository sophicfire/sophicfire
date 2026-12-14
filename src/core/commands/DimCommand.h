// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Dim (horizontal or vertical as pulled), Dimension (with Horizontal / Vertical), DimAligned; each with Continue (the
// right click): one dimension after another along the same line. See docs/commands/dim_linear.md.

#include <optional>
#include <string>

#include "core/Command.h"
#include "core/Dimension.h"

namespace dn {

class DimCommand : public Command {
public:
    DimCommand(const char* name, DimKind kind) : m_name(name), m_kind(kind) {}
    const char* name() const override { return m_name; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Line, Next };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    // The dimension the next point would make (the line through `p` at Stage::Line, the next point at Stage::Next).
    std::unique_ptr<ON_DimLinear> dimWith(const ON_3dPoint& p) const;

    const char* m_name;
    DimKind m_kind;
    bool m_continue = false;
    Stage m_stage = Stage::First;
    ON_Plane m_plane;
    ON_3dPoint m_p1 = ON_3dPoint::UnsetPoint, m_p2 = ON_3dPoint::UnsetPoint;
    // After the first dimension (Continue): the kind it took, and where its line lies.
    DimKind m_made = DimKind::Auto;
    ON_3dPoint m_linePoint = ON_3dPoint::UnsetPoint;
    double m_offset = 0;  // Aligned: the line's distance from the measured points (signed, to the left of p1 -> p2)
    int m_count = 0;
    // A height (points one above the other): the way the last preview stood out, for a distance typed in.
    mutable ON_3dVector m_heightSide = ON_3dVector::UnsetVector;
    bool height() const;
};

}  // namespace dn
