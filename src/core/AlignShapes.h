// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card MTOOLS (docs/commands/model_tools.md): AlignVertices' shapes. A run of picked points (a closed loop or an open
// chain, in the order the edges join them) laid onto a circle, an ellipse, a regular polygon, a wave or a zigzag, in the
// plane that fits them best. Used on a SubD's control points and on a mesh's vertices.
//
// The idea (points of a loop put on a circle, evenly or each at its own angle) is the plain geometric one modelling tools
// describe; the fitting, the names and the code are our own.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class AlignShape { Circle, Ellipse, Polygon, Wave, ZigZag };
const char* alignShapeName(AlignShape s);
std::optional<AlignShape> alignShapeNamed(const std::string& s);

struct AlignShapeOptions {
    AlignShape shape = AlignShape::Circle;
    bool even = true;         // evenly spaced round the shape (else each point keeps its own angle / place along)
    double radius = 0;        // Circle, Polygon (its corners' circle), Ellipse (the long half axis); 0: fitted
    // Card 76L-1: the round shape's centre given (a world point, taken onto the points' plane) instead of fitted; an
    // open run such as a wheel arch's points fits a centre too high (the run is only the arch's top).
    bool hasCentre = false;
    ON_3dPoint centre = ON_3dPoint::Origin;
    // Card FIT-D: the round shape's plane normal given (Normal=y: a wheel arch in the side plane) instead of fitted to
    // the points (a few points of an arch that are not quite in one plane tilt the fitted one).
    bool hasNormal = false;
    ON_3dVector normal = ON_3dVector::ZAxis;
    double ratio = 0;        // Ellipse: short / long axis; 0: fitted
    int sides = 6;            // Polygon
    double rotate = 0;        // Polygon, Ellipse: degrees turned in the plane (0: a corner / the long axis at the first point)
    int count = 0;            // Wave, ZigZag: periods (0: 4 round a loop, 3 along a chain)
    double amplitude = 0;     // Wave, ZigZag: how far out (0: a tenth of the radius / of the chain's length)
    bool alongNormal = false; // Wave, ZigZag: out of the plane (else in it: round a loop outwards, along a chain sideways)
    // Wave, ZigZag on a run of points on (nearly) one line: the surface's normal there (the points' normals averaged), which
    // then stands for the plane's normal (Normal: out of the surface, Plane: sideways along it). Zero: none (loose points),
    // the construction plane's z is used and the wave runs sideways in it.
    ON_3dVector rowNormal = ON_3dVector::ZeroVector;
};

struct AlignShapeResult {
    bool ok = false;
    std::string why;
    std::vector<ON_3dPoint> points;  // the new places, in the order given
    ON_Plane plane;                  // the fitted plane (origin: the shape's centre; z: the loop's turning)
    double radius = 0, radius2 = 0;  // circle / polygon / ellipse sizes used; Wave, ZigZag: the base circle's (loop)
    double amplitude = 0;            // Wave, ZigZag as used
    int count = 0;
    bool closed = false;
};

// The points of `pts` joined by `links` (index pairs into pts, e.g. the edges between picked vertices) put in order: one
// loop (`closed`) or one chain, end to end. When the links do not make one loop or chain (gaps, branches, none given) the
// points are ordered by their angle round their middle in their best plane (closed, three or more points not on a line)
// or along their main direction (open). Gives indices into pts.
std::vector<int> orderPoints(const std::vector<ON_3dPoint>& pts, const std::vector<std::pair<int, int>>& links, bool& closed);

// The points (already in order) laid onto the shape. `fallbackNormal`: the plane's normal when the points lie on a line
// (the construction plane's z). Fewer than 3 points (2 for an open chain's wave) is refused.
AlignShapeResult alignToShape(const std::vector<ON_3dPoint>& ordered, bool closed, const AlignShapeOptions& o,
                              const ON_3dVector& fallbackNormal = ON_3dVector::ZAxis);

// The best plane through points: their middle and the direction they spread least along (unit). False for fewer than 3
// points or points on a line.
bool bestFitPlane(const std::vector<ON_3dPoint>& pts, ON_3dPoint& centre, ON_3dVector& normal);
// The circle through points in a plane fitted by least squares (the algebraic fit), in the plane's x,y. False when they lie on
// a line.
bool fitCircle2d(const std::vector<ON_2dPoint>& p, ON_2dPoint& centre, double& radius);

}  // namespace dn
