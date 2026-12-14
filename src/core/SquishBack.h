// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SquishBack (docs/commands/squish_back.md): curves and points drawn on a surface or mesh made flat by Squish, Smash or
// UnrollSrf, put back on the surface it was made from, where that was then.
//
// The flat result carries what it was made from (saved in the file with it): for each flat face, the original face's
// surface (the flat one has the same (u, v) parameters), and a few points of the flat face itself to tell whether it was
// changed since; for a flat mesh, the original mesh's vertices (the same vertices and faces).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The original of a flat face `flat` (its only face, or face `faceIndex` of it), kept on the flat brep it belongs to.
void markSquished(ON_Brep& flatBrep, int faceIndex, const ON_Surface& original);
// The original of a flat mesh (the same vertices and faces).
void markSquished(ON_Mesh& flatMesh, const ON_Mesh& original);
// The originals kept on the breps in `from` given to `to` too (UnrollSrf's faces joined into one piece).
void carrySquished(ON_Brep& to, const std::vector<const ON_Brep*>& from);

enum class SquishedState {
    None,     // not made by Squish, Smash or UnrollSrf (or from before they kept their originals)
    Changed,  // made by one, but its surface (or mesh) changed since: its (u, v) no longer say where on the original
    Ok,       // at least one face can be squished back
};
SquishedState squishedState(const ON_Geometry& g);

struct SquishBackResult {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    std::vector<size_t> curveFrom;     // curves[k] came from input curve curveFrom[k]
    std::vector<ON_3dPoint> points;
    std::vector<size_t> pointFrom;
    int curvesSkipped = 0, pointsSkipped = 0;  // not on any of the flat surfaces
    int curvesCut = 0;                          // cut where they leave a flat surface (or cross to another)
};

// Each curve and point lying on (or just above or below) one of `flats` taken to the same place on its original:
// a point found on a flat face by its (u, v), on a flat mesh by its triangle and where in it. A curve is cut where it
// leaves a flat face; each run becomes a curve within tol of where its points go (on a mesh a polyline).
SquishBackResult squishBack(const std::vector<const ON_Geometry*>& flats, const std::vector<const ON_Curve*>& curves,
                            const std::vector<ON_3dPoint>& points, double tol);

}  // namespace dn
