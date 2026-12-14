// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BlendCrv (docs/commands/blend_crv.md): a curve joining an end of one curve to an end of another.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class Continuity { Position, Tangency, Curvature };

// One end of a curve to blend from: which end, how smoothly, and how far the blend bulges out there
// (1: the usual).
struct BlendEnd {
    const ON_Curve* curve = nullptr;
    bool atEnd = true;  // the curve's end (else its start)
    Continuity continuity = Continuity::Curvature;
    double bulge = 1;
};

// From a's end to b's end: a straight line when both are Position, a cubic when the most either asks
// is Tangency, a quintic with Curvature. Null with `why` when the ends are the same point.
std::unique_ptr<ON_NurbsCurve> blendCurves(const BlendEnd& a, const BlendEnd& b, std::string& why);

// The same from what is known at each end: where it is, the unit direction leaving it, and the curvature vector
// there. The Bezier control points of the blend (2, 4 or 6 of them; empty when the ends coincide).
struct BlendFrame {
    ON_3dPoint p;
    ON_3dVector out, k;
    Continuity continuity = Continuity::Curvature;
    double bulge = 1;
};
std::vector<ON_3dPoint> blendControlPoints(const BlendFrame& a, const BlendFrame& b);
// The degree blendControlPoints gives for these continuities.
int blendDegree(Continuity a, Continuity b);

}  // namespace dn
