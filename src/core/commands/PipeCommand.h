// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Pipe (docs/commands/pipe.md): pick path curves, give the radius at the start, the end and any points
// between; a round pipe follows each curve.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/Pipe.h"

namespace dn {

class PipeCommand : public Command {
public:
    const char* name() const override { return "Pipe"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // Select: path curves. Start, End: radii at the ends. Point: where to give another radius.
    // Radius: the radius at that point.
    enum class Stage { Select, Start, End, Point, Radius };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const;
    bool option(const std::string& typed);
    bool allClosed(const CommandContext& ctx) const;
    const ON_Curve* path(const CommandContext& ctx, ObjectId id) const;
    // A typed radius (or diameter), or the distance from `from` to a picked point.
    std::optional<double> radiusFrom(const Input& in, const ON_3dPoint& from, const CommandContext& ctx, std::string& why) const;
    // After the start radius: the end radius for open paths, else the points between.
    Step afterStart(CommandContext& ctx);
    Step make(CommandContext& ctx);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_paths;
    bool m_diameter = false;
    PipeCap m_cap = PipeCap::Flat;
    double m_start = 1, m_end = 1;
    std::vector<std::pair<ON_3dPoint, double>> m_between;  // single path only: (point on it, radius)
    ON_3dPoint m_point = ON_3dPoint::UnsetPoint;           // the point waiting for its radius
};

}  // namespace dn
