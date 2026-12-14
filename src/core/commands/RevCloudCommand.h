// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RevCloud (docs/commands/rev_cloud.md): a revision cloud from a closed curve (Object, the default), a rectangle (two
// corners) or a polygon (its points); batch 19: Freehand (pressed and dragged round, let go to close) and
// Style=Calligraphy (an inner edge as well, thick in the middle of each arc and thin at its points).

#include <optional>
#include <vector>

#include "core/Command.h"

namespace dn {

class RevCloudCommand : public Command {
public:
    RevCloudCommand();
    const char* name() const override { return "RevCloud"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Mode { Object, Rectangle, Polygon, Freehand };
    Prompt prompt() const;
    bool option(const std::string& typed);
    // The corners of the outline with `cursor` as the next point (nothing when too few).
    std::vector<ON_3dPoint> outlineWith(const CommandContext& ctx, const std::optional<ON_3dPoint>& cursor) const;
    Step fromCurves(CommandContext& ctx, const std::vector<ObjectId>& ids);
    Step fromCorners(CommandContext& ctx, const std::vector<ON_3dPoint>& corners);
    Step finish(CommandContext& ctx, std::vector<ObjectId> made, int arcs, const std::vector<ObjectId>& used);

    Mode m_mode = Mode::Object;
    double m_arcLength = 0;
    bool m_deleteInput = false;
    bool m_askingLength = false;  // the ArcLength option was chosen: the next number is the arc length
    std::vector<ON_3dPoint> m_points;
    bool m_calligraphy = false;
    std::vector<ON_3dPoint> m_stroke;  // Freehand: the cursor's places while dragging
    bool m_dragging = false;
    // The cloud (and with Calligraphy its inner edge) added for a result; how many curves and arcs.
    void addCloud(CommandContext& ctx, const ON_PolyCurve& cloud, int layer, std::vector<ObjectId>& made, int& arcs) const;
    ON_Plane m_plane = ON_xy_plane;  // construction plane when the first point was given
};

}  // namespace dn
