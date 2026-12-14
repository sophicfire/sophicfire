// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RailRevolve (docs/commands/rail_revolve.md): a profile turned round an axis, its outer end following a rail.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct RailRevolveResult {
    std::unique_ptr<ON_Brep> brep;  // null with `why`
    int sections = 0;
    std::string why;
};

// The profile's end nearer the rail kept on it: at each place along the rail the profile is turned round the axis to
// face it and widened (its distances from the axis scaled) so that end reaches it; its heights are moved to follow the
// rail's height, or with `scaleHeight` scaled by the same ratio. A surface through a row of such profiles, made denser
// until it lies within tol of them midway between.
RailRevolveResult railRevolve(const ON_Curve& profile, const ON_Curve& rail, const ON_Line& axis, bool scaleHeight, double tol);

// The profile placed at the rail's point at parameter s (as railRevolve places it); null if the rail is on the axis there.
std::unique_ptr<ON_NurbsCurve> railRevolveSection(const ON_Curve& profile, const ON_Curve& rail, const ON_Line& axis,
                                                  bool scaleHeight, double s);

}  // namespace dn
