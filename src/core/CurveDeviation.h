// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CrvDeviation (docs/commands/crv_deviation.md): how far apart two curves are, over the part of the shorter one that
// lies alongside the other.

#include <vector>

#include "opennurbs.h"

namespace dn {

struct DeviationMark {
    ON_3dPoint a, b;  // on the first curve and on the second
    double distance = 0;
};

struct CurveDeviation {
    bool ok = false;
    DeviationMark largest, smallest;
    double overlap = 1;        // share of the shorter curve compared
    bool overlapping = true;   // false: the shorter one lies nowhere alongside the other (all of it compared)
    std::vector<DeviationMark> hairs;  // a sample of the distances along the way (at most about 100)
};

// The distances from points along each curve to the other (where they lie alongside), the largest and smallest found
// closely (golden section between samples). Marks are given as (point on a, point on b).
CurveDeviation curveDeviation(const ON_Curve& a, const ON_Curve& b, double tol);

}  // namespace dn
