// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C2 (docs/commands/batch74_design_moves_library.md "74C2"): a facade region the facade moves share. A move may
// name part of a facade only: `region: {x: [a, b], y: [a, b]}` as shares of the facade (x along it, from its left end
// as seen from outside; y up the storeys `levels` names, from the lowest one's foot to the highest one's top), and/or
// `bays`: every | alternate | a pattern "A B B" (the bays marked `mark`, the pattern's first letter unless named, are
// treated) | a list of bay numbers [1, 3, -1] (from 1 along the facade, negative from its far end); `widths` the bays'
// widths in metres (one width: the facade divided into the nearest whole number of equal bays; several: cycled, the
// whole stretched to fit), else the building's bay. `region.on` (else the move's `on`) names the facades.
// The helper turns it into the facade's rectangles; the moves clip to them, and outside them the facade stays as the
// style made it. Plain C++ and openNURBS, no Qt.

#include <string>
#include <vector>

#include "core/arch/StyleMovesImpl.h"

namespace dn::arch::moves::impl {

struct FacadeRegion {
    bool given = false;           // a region or bays named
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
    std::string bays;             // "": none; every, alternate, or a pattern ("a b b")
    std::string mark;             // the pattern's letter treated (lower case)
    std::vector<int> list;        // bay numbers from 1 (negative: from the far end)
    std::vector<double> widths;   // model units; empty: `bay`
    double bay = 0;               // the building's bay (model units)
    std::string on;               // region.on (empty: the move's)
};

// The move's region (`region`, `bays`, `widths`, `mark`; `span` [a, b] for undulating_wall, the same as region.x).
// False with why when it is written wrong; r.given false when the move names none.
bool readRegion(const Json& mv, const Work& w, FacadeRegion& r, std::string& why);

// A stretch of a facade: s along it from its start a, z absolute (model units); bay its number from 1 (0: no bays).
struct FacadeRect {
    double s0 = 0, s1 = 0, z0 = 0, z1 = 0;
    int bay = 0;
};
// The bays of a facade L long ([s0, s1] each).
std::vector<std::pair<double, double>> baysOf(const FacadeRegion& r, double L, double m);
// The stretches the region names on facade f, the facade's height from zLo to zHi (y's shares of it).
std::vector<FacadeRect> rectsOn(const FacadeRegion& r, const Facade& f, double zLo, double zHi, double m);
// The facade cut down to [s0, s1]: its ends turn convex only where the stretch reaches the facade's own ends.
Facade subFacade(const Facade& f, double s0, double s1);
// "x 0.2-1, alternate bays" for a move's report (empty when no region).
std::string regionText(const FacadeRegion& r);
// Does the move honour a region (the facade moves of StyleMovesWalls.cpp that read it)?
bool takesRegion(const std::string& op);

}  // namespace dn::arch::moves::impl
