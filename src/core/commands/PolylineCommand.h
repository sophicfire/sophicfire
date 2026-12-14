// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Polyline: a chain of straight and arc segments as one curve. Lines: the same chain as separate curves.
// See docs/commands/polyline_lines.md and docs/commands/polyline_arc.md.

#include <memory>
#include <optional>

#include "core/Command.h"

namespace dn {

class PolylineCommand : public Command {
public:
    explicit PolylineCommand(bool separateLines) : m_lines(separateLines) {}
    const char* name() const override { return m_lines ? "Lines" : "Polyline"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::vector<PreviewPolyline> snapTargets() const override;
    std::vector<std::shared_ptr<const ON_Curve>> snapCurves() const override;

private:
    Prompt prompt() const;
    // Where the next vertex goes for a picked or typed point, after the length lock (Line mode).
    std::optional<ON_3dPoint> nextVertex(const CommandContext& ctx, const ON_3dPoint& p) const;
    // Arc mode: the arc from the last vertex to `p`, leaving along the given direction or tangent
    // to the previous segment.
    std::optional<ON_Arc> nextArc(const CommandContext& ctx, const ON_3dPoint& p) const;
    std::optional<ON_3dVector> tangentAtEnd() const;  // direction the chain leaves its last vertex
    bool needsDirection() const;  // Arc mode waiting for the start direction
    // The segments so far (plus an optional closing one) as curves.
    std::vector<std::unique_ptr<ON_Curve>> segmentCurves() const;
    Step finish(CommandContext& ctx, bool closed, const std::optional<ON_Arc>& closingArc = std::nullopt);
    void pop();  // removes the last vertex and its segment

    bool m_lines;
    std::vector<ON_3dPoint> m_points;
    std::vector<std::optional<ON_Arc>> m_arcs;  // per segment (m_points.size() - 1): set for arc segments
    std::optional<double> m_length;
    bool m_arcMode = false;
    bool m_directionNext = false;          // Direction chosen for the next arc
    std::optional<ON_3dVector> m_direction;  // given start direction for the next arc
    // ---- docs/commands/draw_partials_finish.md: ByArc (tangent), ByArcToPoint (through a point, then the end),
    // ByArcWithCenter (round a centre, then the end); ByLine is Mode=Line. A radius typed in Arc mode (tangent arcs).
    enum class ArcKind { Tangent, ToPoint, WithCenter };
    ArcKind m_arcKind = ArcKind::Tangent;
    std::optional<ON_3dPoint> m_through;  // ToPoint: the point the next arc passes
    std::optional<ON_3dPoint> m_center;   // WithCenter: the next arc's centre
    std::optional<double> m_arcRadius;    // Tangent: the next arc's radius
    std::vector<ON_Line> helperLines() const;  // Helpers=Yes: along and square to the last segment at its end
    bool setKind(const std::string& typed);  // ByLine, ByArc, ByArcToPoint, ByArcWithCenter
};

}  // namespace dn
