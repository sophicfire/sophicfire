// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49A (docs/commands/arch_styles.md): simple mass operations a style asks for, applied to the plans before the
// 45C rules make the building: pilotis (the lower storeys open between columns, a glass line set in), the whole lifted
// over a smaller base (cantilever), a corner carved out of some storeys, blocks of storeys slid alternately (staggered
// stacking), a courtyard cut into a solid block; and the plinth a building stands on. Plain C++, no Qt.

#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"

namespace dn::arch::building {

struct MassPlan {
    std::string why;                     // a wrong word (the op or a side), else empty
    Region base;                         // the footprint after the courtyard cut
    bool plinth = false;
    bool posts = false;                  // card 73C: short posts under a deck (Rules::postHeight) instead of open storeys
    int open = 0;                        // pilotis: storeys 0 .. open - 1 are open
    double openInset = 0;                // and their glass line this far in (model units)
    double columnSize = 0.5;             // pilotis' columns (model units)
    std::vector<Rules::MassOp> ops;      // in model units
    std::vector<Rules::MassOp> forms;    // card 59A: twist, lean, taper ... in order, lengths in metres (MassForm.h)
    double m = 1, eps = 1e-6;
    // Storey i's plan (of n) changed by the ops (pilotis' glass line, cantilever's smaller base, carving, staggering).
    void storeyPlan(int i, int n, Region& plan) const;
    bool isOpen(int i) const { return i < open; }
};

MassPlan massPlan(const Rules& rules, const Region& base, double m, double eps, std::vector<std::string>& warnings);

// The region grown (d > 0) or shrunk (d < 0) with mitred corners; false when nothing is left.
bool offsetRegion(const Region& g, double d, Region& out);

// The region with each edge moved in by its distance (outer ring's edges, then the holes'), the largest part left; the
// region itself when nothing is left.
Region shrunkBySides(const Region& g, const std::vector<double>& dist, double eps);

// Does a plan edge whose outward normal looks to `bearing` belong to `sides` ("all", "S", "N E", "front" never here)?
bool onSides(const std::string& sides, double bearing);

}  // namespace dn::arch::building
