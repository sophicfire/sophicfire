// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Whether two objects lie exactly on each other (SelDup, docs/commands/select_by_type.md).

#include "opennurbs.h"

namespace dn {

// Same kind, and the same within `tol`: points at one place; curves through the same points (either way round); surfaces
// and polysurfaces with the same corners, edges and faces; meshes with the same vertices; texts with the same words at
// the same place.
bool sameGeometry(const ON_Geometry& a, const ON_Geometry& b, double tol);

}  // namespace dn
