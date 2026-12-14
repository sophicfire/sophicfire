// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39Y (docs/commands/batch39_plan.md): a generated mesh put right in one step, for AlignReference and Import
// Orient=Yes: turned so its up is +z, its mirror plane found (vertical, once up is +z) and turned onto x = 0, sized to
// a known measure (its height, length, width, longest side, or the height of its biggest upward-facing area: Level, a
// seat or a table top), on the construction plane and centred. One transform for all the objects.

#include <string>
#include <vector>

#include "core/Document.h"
#include "core/MeshFit.h"

namespace dn {

struct OrientRequest {
    AlignRequest align;          // up, base, centre, and sizeAlong / size (height, length, width, longest)
    double level = 0;            // > 0: scaled so the biggest upward-facing area is this high above the bottom
    std::string mirror = "no";   // "find": report the mirror plane; "align": also turn and move it onto x = 0
};

struct OrientResult {
    bool ok = false;
    std::string text;   // what was done, for the command's answer
    std::string error;
};

// Turns, sizes and moves the objects (their geometry replaced in `doc`); `cplaneZ` the construction plane's height.
OrientResult orientReference(Document& doc, const std::vector<ObjectId>& ids, const OrientRequest& req, double cplaneZ);

}  // namespace dn
