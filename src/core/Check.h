// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Check, SelBadObjects (docs/commands/check.md): whether an object is valid, and what else is worth knowing about it
// (closed or open, naked edges, very short edges).

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct CheckResult {
    bool valid = true;
    std::string summary;               // one sentence: "valid. Closed solid, 6 faces, 12 edges." / "NOT valid — ..."
    std::vector<std::string> details;  // when not valid: openNURBS's own words, the first lines
    // Card 35L-B (docs/commands/ai_modeling_logic.md): a closed solid or mesh whose normals face inward (negative
    // volume). Still valid to openNURBS, but Booleans, weights and printing go wrong: check valid lists it as a problem.
    bool inward = false;
    double volume = 0;  // the signed volume when measured (closed solids and meshes)
};

// openNURBS's check, plus edges lying off their faces (farther than 10 x tol and than their own tolerance; within their own
// tolerance they are joined with a gap, mentioned but valid); very short edges: under 10 x tol.
CheckResult checkGeometry(const ON_Geometry& g, double tol);

// CheckNewObjects (docs/commands/analyze_small_tools.md): while on, the objects each command makes or changes are
// checked when it finishes (the runner does it). For this run of the program only.
bool& checkNewObjects();

}  // namespace dn
