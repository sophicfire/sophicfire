// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Match (docs/commands/match_crv.md): an end of a curve moved onto an end of another curve (or a surface edge), meeting
// it in position, tangency or curvature, by moving the control points near that end.

#include <memory>
#include <string>

#include "core/Blend.h"  // Continuity
#include "opennurbs.h"

namespace dn {

// What a curve end is matched to: the point, the unit direction the target leaves it in, and the curvature vector
// there (towards the centre, length 1 / radius; zero when straight). The matched curve leaves the point in -out.
struct MatchFrame {
    ON_3dPoint p;
    ON_3dVector out, k;
};

// The frame at the end (atEnd) or start of `c`, read from inside the curve.
MatchFrame endFrame(const ON_Curve& c, bool atEnd);
// The frame halfway between the ends of a and b (Average): a meets it leaving in the averaged direction, b the other way;
// `forB` gets the same point seen from b.
MatchFrame averageFrame(const MatchFrame& a, const MatchFrame& b, MatchFrame& forB);

// How much of the other end is kept: None (it may move with the rest), or its position, tangency or curvature.
enum class Preserve { None, Position, Tangency, Curvature };

struct MatchResult {
    std::unique_ptr<ON_Curve> curve;  // null with `why`
    int knotsAdded = 0;
    bool weightsRemoved = false;      // a rational curve (arc, circle, ellipse) was refitted without weights first
    bool degreeRaised = false;        // a degree-1 curve (a line) was raised to degree 3
    std::string why;
};

// The end (atEnd) or start of `c` matched to `target`. A polycurve has only its piece at that end changed.
MatchResult matchCurveEnd(const ON_Curve& c, bool atEnd, const MatchFrame& target, Continuity continuity, Preserve preserve,
                          double tol);

}  // namespace dn
