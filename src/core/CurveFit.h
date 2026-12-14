// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FitCrv and Fair (docs/commands/fit_fair.md): a curve refitted with as few control points as keep it within a
// tolerance; and a curve's small bumps smoothed away within a tolerance.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct FitResult {
    std::unique_ptr<ON_Curve> curve;  // null when skipped (`why`)
    int before = 0, after = 0;        // control points
    double deviation = 0;             // how far the result lies from the curve at most
    std::string why;
};

// `c` refitted with evenly spaced knots of `degree`, each piece between its corners with the fewest control points
// that keep it within `tol`; ends and corners stay where they are. Lines and arcs are left (nothing to gain).
FitResult refitToTolerance(const ON_Curve& c, double tol, int degree, double docTol);

struct FairResult {
    std::unique_ptr<ON_Curve> curve;  // null when skipped (`why`)
    int flipsBefore = 0, flipsAfter = 0;  // times the curvature changes direction along it
    double moved = 0;                 // how far it moved at most
    std::string why;
};

// `c` with its control points moved so its curvature changes as little as it can (the third differences of the
// control points made small) while it moves at most `tol`; the same number of control points. `keep`: what stays at
// each end of an open piece: 0 the point, 1 also the direction, 2 also the curvature. Corners stay.
FairResult fairCurve(const ON_Curve& c, double tol, int keep, double docTol);

// Times the curvature of `c` changes direction along it (a bump is two), ignoring places where it is nearly straight.
int curvatureFlips(const ON_Curve& c);

}  // namespace dn
