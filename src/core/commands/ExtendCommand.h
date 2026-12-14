// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Extend: lengthen a curve's picked end along itself to the first boundary ahead.
// See docs/commands/extend.md.

#include <memory>
#include <optional>

#include "core/Command.h"

namespace dn {

class ExtendCommand : public Command {
public:
    ExtendCommand();
    const char* name() const override { return "Extend"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    struct Change {
        ObjectId id;
        std::shared_ptr<const ON_Geometry> before;
    };
    Prompt prompt() const;
    Step useBoundaries(CommandContext& ctx, std::vector<ObjectId> ids);
    Step extend(CommandContext& ctx, ObjectId id, const ON_3dPoint& at);
    Step finish(CommandContext& ctx);
    // ---- docs/commands/draw_partials_finish.md: the flyout's arc buttons (Arc, Keep radius / Center / ToPoint): no
    // boundaries; pick a curve's end, (the centre,) then where the arc ends.
    Step arcInput(CommandContext& ctx, const Input& in);
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::optional<int> m_arcWay;  // ArcExtension as int
    ObjectId m_arcId = 0;
    bool m_arcAtEnd = true;
    std::optional<ON_3dPoint> m_arcCenter;

    bool m_picking = false;
    // Type: 0 Natural, 1 Line, 2 Arc, 3 Smooth (docs/commands/draw_partials_finish.md adds the last two); starts as last
    // time, remembered when the command ends.
    int m_type;
    std::vector<ObjectId> m_boundaries;
    std::vector<Change> m_done;
};

}  // namespace dn
