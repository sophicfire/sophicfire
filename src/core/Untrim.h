// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Untrim, UntrimHoles, UntrimAllHoles, UntrimBorder, UntrimAll (docs/commands/untrim.md): trim loops taken off
// faces, which then show more of the surface they lie on.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct UntrimResult {
    std::unique_ptr<ON_Brep> brep;                    // the object as it is now; null when refused (why says so)
    std::vector<std::unique_ptr<ON_Brep>> separated;  // faces that came out of a polysurface on their own
    std::vector<std::unique_ptr<ON_Curve>> trims;     // the trim loops taken off, as curves (for KeepTrimObjects)
    int filled = 0;                                   // holes filled
    std::string why;
};

// Whether a face is trimmed at all: a hole, or an outer boundary that is not the surface's own.
bool isTrimmed(const ON_BrepFace& f);

// The trim loop through edge `edge` taken off. A hole is filled; in a polysurface the faces lining it (a hole's
// wall, down to where it comes out through another face or ends on a bottom) go too, and the hole's other end is
// filled as well, so a solid stays closed. An outer boundary goes back to the surface's own edges (its holes
// kept); a face of a polysurface then comes out on its own. With `holesOnly` an edge that is not on a hole is
// refused.
UntrimResult untrimAtEdge(const ON_Brep& b, int edge, bool holesOnly, double tol);

// What lines the hole bounded by inner loop `loop`: the faces of its wall (and a blind hole's bottom), and the hole
// loops it runs between (this one, and where a through hole comes out). Not ok when the lining joins the face's own
// outline (not a hole).
struct HoleLining {
    std::vector<int> walls;
    std::vector<int> loops;
    bool ok = false;
};
HoleLining holeLining(const ON_Brep& b, int loop);

// Every hole of every face filled (walls removed as above).
UntrimResult untrimAllHoles(const ON_Brep& b, double tol);

// Face `face` back to its surface's own edges: `border` its outer boundary (holes kept), else everything.
UntrimResult untrimFace(const ON_Brep& b, int face, bool border, double tol);

}  // namespace dn
