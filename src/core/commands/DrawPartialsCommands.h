// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Finishing the partly done drawing commands (docs/commands/draw_partials_finish.md): the ways of drawing Arc, Circle
// and Line hand over to these (the command keeps its own name); the new commands register themselves at the bottom of
// DrawPartialsCommands.cpp.

#include <functional>
#include <memory>

#include "core/Command.h"

namespace dn {

// Circle: Tangent, Tangent, Radius / Tangent (three curves or points). Arc: Tangent, Tangent, Radius / Tangent to
// Curves (two curves and a point on the arc).
enum class TangentWay { CircleTTR, CircleTangent, ArcTTR, ArcTangent };
// Card B-A (docs/commands/buttons_finish.md): with a sink, the circle made is handed to it (and the command ends as the
// sink answers) instead of being added: Sphere's and Cylinder's base drawn these ways.
using CircleSink = std::function<Step(CommandContext&, const ON_Circle&)>;
std::unique_ptr<Command> makeTangentCircle(TangentWay way, CircleSink sink = {});
// Circle, Around Curve: round a curve at a point on it, square to it.
std::unique_ptr<Command> makeCircleAroundCurve(CircleSink sink = {});
// Circle, Fit Points: the circle nearest the selected points.
std::unique_ptr<Command> makeCircleFitPoints(CircleSink sink = {});
// Line, Extension / Arc, Extension: a line or arc going on from a curve's end, tangent to it.
std::unique_ptr<Command> makeExtension(bool arc);

// ShowEnds' ends kept shown after it (until ShowEndsOff), as marks to draw.
std::vector<PreviewMarks> keptEndMarks(const Document& doc);

}  // namespace dn
