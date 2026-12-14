// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubD symmetry (docs/commands/subd_select.md: Reflect, Radiate, RadiateFind, RemoveSymmetry). The symmetry is an
// openNURBS ON_Symmetry kept on the SubD itself as user data (written into the 3dm file with it, and moved with it by
// Move, Rotate, Mirror ...). Public openNURBS has no way to set a SubD's own symmetry, so this is DNURBS's record.
//
// While a SubD has one, moving its control points keeps it symmetric: each moved point carries its copies along, and
// points on the mirror plane (or the rotation axis) stay on it.

#include <vector>

#include "opennurbs.h"

namespace dn {

// The SubD's symmetry; ON_Symmetry::Unset when it has none.
ON_Symmetry subdSymmetry(const ON_SubD& s);
// Sets it (Unset: removes it).
void setSubDSymmetry(ON_SubD& s, const ON_Symmetry& sym);

// How near two points must be to count as copies of each other (scaled to the points' size).
double symmetryTolerance(const std::vector<ON_3dPoint>& pts);
// For each point, its copies under the symmetry's transformations 1 .. MotifCount()-1 (index of the matching point, -1
// when none matches).
std::vector<std::vector<int>> symmetryPartners(const std::vector<ON_3dPoint>& pts, const ON_Symmetry& sym);
// Whether a point is fixed by the symmetry (on the mirror plane or the rotation axis), and the point moved onto that
// plane or axis.
bool onSymmetryFixed(const ON_Symmetry& sym, const ON_3dPoint& p, double tol);
ON_3dPoint ontoSymmetryFixed(const ON_Symmetry& sym, const ON_3dPoint& p);
// `after` (control points) with every point that changed from `before` carried to its copies, points that were fixed
// kept fixed. Nothing changes when the symmetry is unset.
std::vector<ON_3dPoint> symmetricPoints(const ON_Symmetry& sym, const std::vector<ON_3dPoint>& before, std::vector<ON_3dPoint> after);
// Whether every point has all its copies (the SubD is still symmetric).
bool pointsSymmetric(const std::vector<ON_3dPoint>& pts, const ON_Symmetry& sym);

}  // namespace dn
