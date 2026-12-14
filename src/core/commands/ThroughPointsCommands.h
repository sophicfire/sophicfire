// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CurveThroughPt, CurveThroughPolyline, LineThroughPt (docs/commands/through_points.md): a curve through (or with as
// control points) the selected point objects, point clouds or polylines' vertices; a least-squares line through points.
// The originals stay; the new curves go on the current layer and are selected.

#include "core/Command.h"

namespace dn {

// CurveThroughPt (point objects, ordered as a nearest-neighbour chain; each point cloud in its own order) and
// CurveThroughPolyline (each polyline's vertices): options Degree, Type=Interpolate|ControlPoints, Closed.
// CurveThroughPolyline's toolbar variants pass "Control point" or "Interpolated" to set the type.
class CurveThroughPtCommand : public Command {
public:
    explicit CurveThroughPtCommand(bool polyline);
    const char* name() const override { return m_polyline ? "CurveThroughPolyline" : "CurveThroughPt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    // The options the next run starts from (saved when a run finishes; tests reset them).
    struct Options {
        int degree = 3;
        bool interpolate = true;
        bool closed = false;
    };
    static Options& remembered(bool polyline);

private:
    Prompt prompt() const;
    // The point lists of the selection (empty: nothing usable selected).
    std::vector<std::vector<ON_3dPoint>> pointSets(const CommandContext& ctx, std::vector<bool>& closedSets) const;
    Step run(CommandContext& ctx);
    bool m_polyline;
    bool m_askingDegree = false;
    Options m_opt;
};

// LineThroughPt: the line nearest the selected point objects and point clouds' points (least squares).
class LineThroughPtCommand : public Command {
public:
    const char* name() const override { return "LineThroughPt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn
