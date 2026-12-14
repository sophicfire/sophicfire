// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Shell on solids with curved faces (docs/commands/shell_curved.md).

#include <vector>

#include "core/MoveFace.h"

namespace dn {

// `b` hollowed with walls `thickness` thick inside it, the flat faces `open` taken away (a rim of wall round each);
// no openings: a sealed hollow. Every kept face is moved in by the thickness; where two faces meet at an angle the
// moved faces are cut where they cross (grown first, so they do cross); faces meeting smoothly join as they are.
// Refused (with `why`) when an opening is not flat, the wall is thicker than a curved face's bend allows, or the
// pieces do not close up into a valid solid.
MoveFacesResult shellCurved(const ON_Brep& b, const std::vector<int>& open, double thickness, double tol);

// An open polysurface or surface (a box without its top, a ball trimmed flat): its flat openings capped first, and
// the caps become openings (with any faces of `open`). Refused when an opening is not flat or it does not close up.
MoveFacesResult shellOpenBrep(const ON_Brep& b, const std::vector<int>& open, double thickness, double tol);

// The thickest wall the curved faces of `b` (but `open`) allow: the smallest radius of their inward bends (the
// surface folds over when moved farther). ON_DBL_MAX when nothing bends that way.
double maxShellThickness(const ON_Brep& b, const std::vector<int>& open);

}  // namespace dn
