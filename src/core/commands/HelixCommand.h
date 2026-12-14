// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Helix (right click: Vertical) and Spiral (right click: Flat). See docs/commands/helix_spiral.md.

#include <optional>
#include <string>

#include "core/Command.h"
#include "core/Helix.h"

namespace dn {

class HelixCommand : public Command {
public:
    enum class Kind { Helix, Spiral };
    explicit HelixCommand(Kind k) : m_kind(k) {}
    const char* name() const override { return m_kind == Kind::Helix ? "Helix" : "Spiral"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Start, End, Radius, Radius2, Value };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }
    double axisLength() const;             // 0 for Flat
    ON_3dVector axis(const CommandContext& ctx) const;  // unit, from start towards end (the plane's normal when Flat)
    double turnsFor(double r0, double r1) const;        // from Turns or, after Pitch was given, from the pitch
    // The curve with this radius point (or radius) as the last input; nullopt if it makes none.
    std::optional<HelixSpec> specWith(const CommandContext& ctx, const std::optional<ON_3dPoint>& p, std::optional<double> r) const;
    Step make(CommandContext& ctx, const HelixSpec& s);
    bool option(const std::string& typed);

    Kind m_kind;
    Stage m_stage = Stage::Start;
    Stage m_back = Stage::Start;  // the stage to return to after an option's value
    bool m_vertical = false;      // Helix: the axis along the construction plane's normal
    bool m_flat = false;          // Spiral: in the construction plane
    ON_Plane m_plane;
    ON_3dPoint m_start = ON_3dPoint::UnsetPoint, m_end = ON_3dPoint::UnsetPoint;
    double m_r0 = 0;              // Spiral: the first radius
    ON_3dVector m_startDir = ON_3dVector::UnsetVector;  // Spiral: where it starts round the axis (from the first radius point)
    double m_turns = 10;
    std::optional<double> m_pitch;  // set when the pitch was given (turns follow from it)
    bool m_left = false;
    std::string m_pending;
};

}  // namespace dn
