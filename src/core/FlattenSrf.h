// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FlattenSrf (docs/commands/flatten_srf.md): the flat outline of a strip of surface between two of its edges: points
// along both edges paired across the strip, the strip between them laid out flat triangle by triangle keeping their
// lengths, and the two edges as laid out joined by straight lines at the ends into one closed curve.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct FlattenResult {
    std::unique_ptr<ON_Curve> outline;  // closed, in the world XY plane from the origin; null with `why`
    int samples = 0;                    // points on each edge
    bool acrossFace = false;            // paired across one face (exact for a developable one); else by length
    // Paired across a face: the most a straight rung is shorter than the way across the face between its ends, as a
    // share of that (0 for a developable strip whose rungs are straight on it).
    double across = 0;
    std::string why;
};

// Edges ea of a and eb of b (a and b may be the same brep), points about `spacing` apart along the longer.
FlattenResult flattenEdges(const ON_Brep& a, int ea, const ON_Brep& b, int eb, double spacing, double tol);

// A round spacing for two edges: the longer one's length / 50, rounded down to 1, 2 or 5 times a power of ten.
double defaultFlattenSpacing(const ON_Brep& a, int ea, const ON_Brep& b, int eb);

}  // namespace dn
