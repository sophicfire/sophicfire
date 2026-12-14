// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Split, Isocurve (docs/commands/split_isocurve.md): a surface cut along its own parameter lines.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// A parameter line of a face: at u = value (dir 0; it runs along v) or v = value (dir 1; it runs along u).
struct IsoLine {
    int dir = 0;
    double value = 0;
};

// The stretches of the line that lie inside the face's trims, as intervals of the parameter it runs
// along (v for dir 0, u for dir 1).
std::vector<ON_Interval> isoIntervals(const ON_BrepFace& f, const IsoLine& line);
// Whether (u, v) lies inside the face's trims (a place on the surface's own edge counts as inside).
bool insideTrims(const ON_BrepFace& f, double u, double v);
// Those stretches in space (for the preview).
std::vector<std::unique_ptr<ON_Curve>> isoCurves(const ON_BrepFace& f, const IsoLine& line);

struct IsoSplit {
    // A single surface: its pieces (an untrimmed surface gives untrimmed pieces). Empty when not cut.
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    // A face of a polysurface: the polysurface with that face divided (null when not cut).
    std::unique_ptr<ON_Brep> whole;
    std::string why;  // when nothing was cut
};
IsoSplit splitAtIsoLines(const ON_Brep& b, int face, const std::vector<IsoLine>& lines, double tol);

}  // namespace dn
