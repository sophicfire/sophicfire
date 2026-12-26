// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Connect, CloseCrv, SubCrv, ExtractSubCrv, DeleteSubCrv (docs/commands/curve_edit_tools.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class ConnectExtension { Line, Natural };

struct ConnectCurvesResult {
    std::unique_ptr<ON_Curve> a, b;  // the two curves, meeting; or, joined, `a` alone
    std::string why;                 // when they could not be made to meet
};
// `a` and `b` lengthened or shortened at the ends nearest `nearA` and `nearB` until they meet. Line: ends lengthened
// along their end tangents; Natural: lines straight on, arcs round their circles. `join`: one curve.
ConnectCurvesResult connectCurves(const ON_Curve& a, const ON_3dPoint& nearA, const ON_Curve& b, const ON_3dPoint& nearB,
                            ConnectExtension ext, bool join, double tol);

// `c` closed: its ends put together when they are within `gap`, otherwise joined by a line. Null when it is closed
// already.
std::unique_ptr<ON_Curve> closeCurve(const ON_Curve& c, double gap, double tol);

// The part of `c` between the points nearest `p1` and `p2`. On a closed curve the part from p1 to p2 the curve's way
// round (`otherWay`: the other part).
std::unique_ptr<ON_Curve> subCurve(const ON_Curve& c, const ON_3dPoint& p1, const ON_3dPoint& p2, bool otherWay, double tol);
// What is left of `c` when that part is taken away: an open curve's two ends (one when the part reaches an end); a
// closed curve's other part.
std::vector<std::unique_ptr<ON_Curve>> withoutSubCurve(const ON_Curve& c, const ON_3dPoint& p1, const ON_3dPoint& p2,
                                                       bool otherWay, double tol);

}  // namespace dn
