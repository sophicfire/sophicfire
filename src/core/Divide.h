// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Divide (docs/commands/divide.md): points along a curve at equal lengths measured along it.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct DivideSpec {
    bool byLength = false;  // false: `count` equal segments; true: every `length` from the start
    int count = 4;
    double length = 1;
    bool markEnds = true;   // points at the ends of an open curve
};

// The parameters of the division points of `c`, in order from its start. Closed curves: the start (seam)
// is a division point and is not repeated at the end. Empty, with `why`, when `spec` cannot divide `c`.
std::vector<double> divideCurve(const ON_Curve& c, const DivideSpec& spec, double tol, std::string& why);

// `c` cut into pieces at its division points (the curve's own ends are not cuts), in order.
std::vector<std::unique_ptr<ON_Curve>> divideIntoSegments(const ON_Curve& c, const DivideSpec& spec, double tol,
                                                           std::string& why);

}  // namespace dn
