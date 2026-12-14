// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The size and place of a primitive (Box, Plane, Sphere, Cylinder, Cone, TruncatedCone, Torus, Ellipsoid) as its
// command worked it out from the points given. The NURBS commands make a solid from it; given a sink, they hand the
// shape to it instead, so the mesh primitives (docs/commands/mesh_primitives.md) reuse the same input exactly.

#include <array>
#include <functional>
#include <string>

#include "core/Command.h"

namespace dn {

struct PrimitiveShape {
    enum class Kind { Box, Plane, Sphere, Cylinder, Cone, TruncatedCone, Torus, Ellipsoid };
    Kind kind = Kind::Box;
    // Box: bottom four corners, then the top four above them. Plane: the first four, in order round the rectangle.
    std::array<ON_3dPoint, 8> corners{};
    // Sphere: the equator. Cylinder, Cone, TruncatedCone: the bottom circle. Torus: the circle the tube goes round.
    ON_Circle circle;
    // Cylinder, Cone, TruncatedCone: along the circle's normal (negative: the other way).
    double height = 0;
    // TruncatedCone: the top radius. Torus: the tube's radius.
    double radius2 = 0;
    // Ellipsoid: the frame and the half axes along its x, y and z.
    ON_Plane frame = ON_xy_plane;
    double a = 0, b = 0, c = 0;
};

// Takes the shape and adds what it makes to the document; false (with why) when it could not.
using PrimitiveSink = std::function<bool(CommandContext&, const PrimitiveShape&, std::string& why)>;

// A primitive command's end when it has a sink.
inline Step sendShape(CommandContext& ctx, const PrimitiveSink& sink, const PrimitiveShape& shape)
{
    std::string why;
    if (!sink(ctx, shape, why)) return {Step::State::Cancelled, {}, why};
    return {Step::State::Done, {}, {}};
}

}  // namespace dn
