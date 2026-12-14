// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Convert and SimplifyCrv (docs/commands/crv_convert.md): curves as straight segments, or tangent arcs, within a
// tolerance; and the pieces of a curve that are lines or arcs made true lines and arcs.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct ConvertOptions {
    bool arcs = false;          // tangent arcs (pairs of arcs, biarcs) instead of straight segments
    double tolerance = 0.01;    // how far the result may lie from the curve
    double angle = 0;           // lines: the most adjacent segments may turn (radians); 0: no limit
    double minLength = 0;       // segments are not split below this length; 0: no limit
    double maxLength = 0;       // segments are split above this length; 0: no limit
    bool simplifyInput = true;  // pieces that are lines (and, for arcs, arcs) already are kept as they are
};

struct ConvertResult {
    std::unique_ptr<ON_Curve> curve;  // lines and arcs (a polycurve, or a polyline when all lines); null with `why`
    int lines = 0, arcs = 0;
    double deviation = 0;             // the largest distance found between the result and the curve
    std::string why;
};

// `c` converted; its corners stay where they are (each piece between them is converted on its own). `docTol`: the
// document's tolerance, for recognising lines and arcs and corners.
ConvertResult convertCurve(const ON_Curve& c, const ConvertOptions& o, double docTol);

struct SimplifyResult {
    std::unique_ptr<ON_Curve> curve;  // null when nothing changed
    int lines = 0, arcs = 0;
};

// The pieces of `c` lying within `tol` of a line or a circle replaced by true lines and arcs; lines in a row along one
// line, and arcs in a row on one circle, made one.
SimplifyResult simplifyCurve(const ON_Curve& c, double tol);

}  // namespace dn
