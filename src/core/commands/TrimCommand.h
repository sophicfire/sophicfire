// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Trim: cut away the picked part of a curve between where cutting curves and surfaces cross it, or the
// picked part of a surface between where they cut it. See docs/commands/trim.md and
// split_trim_surfaces.md.

#include <memory>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class TrimCommand : public Command {
public:
    const char* name() const override { return "Trim"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    // One trim, so Undo inside the command can put it back.
    struct Done {
        ObjectId id;
        std::shared_ptr<const ON_Geometry> before;
        std::vector<ObjectId> added;  // further pieces left over (when a middle part was cut out)
    };
    // One curve's pieces between its cuts: positions (in segmentCount units) where it is cut, whether
    // it is closed, and its length in those units. Empty cuts: nothing cuts it.
    struct Cuts {
        std::vector<double> at;
        bool closed = false;
        double n = 0;
    };
    Prompt prompt() const;
    Step useCutters(CommandContext& ctx, std::vector<ObjectId> ids);
    Step trim(CommandContext& ctx, ObjectId id, const ON_3dPoint& at);
    Step trimBox(CommandContext& ctx, const Input& in);
    Step trimFace(CommandContext& ctx, ObjectId id, int face, const ON_3dPoint& at);
    // The cutters' geometry, leaving out `id` itself.
    std::vector<const ON_Geometry*> cutterGeometry(CommandContext& ctx, ObjectId id) const;
    // Cutting curves for `id`, and where they cut it; a message when it cannot be trimmed.
    std::string cutsFor(CommandContext& ctx, ObjectId id, Cuts& out) const;
    static int pieceAt(const Cuts& cuts, double position);
    // Takes the pieces marked away from the curve; a message when that fails (nothing changed then).
    std::string remove(CommandContext& ctx, ObjectId id, const Cuts& cuts, const std::vector<bool>& away, Done& done);
    Step finish(CommandContext& ctx);

    bool m_picking = false;  // cutters chosen; now picking parts to cut away
    std::vector<ObjectId> m_cutters;
    std::vector<std::vector<Done>> m_done;  // per step (a click, or a box): the curves it trimmed
};

}  // namespace dn
