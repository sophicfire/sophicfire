// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// UnrollSrf (docs/commands/unroll_srf.md): a surface laid out flat, keeping its lengths (exactly for a developable
// surface, as near as it goes for others).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct UnrollResult {
    std::unique_ptr<ON_Brep> brep;   // a flat single face in the world XY plane (trims kept); null with `why`
    double areaBefore = 0, areaAfter = 0;
    double stretch = 0;              // the most any edge of the sampling grid changed length, as a share of it
    std::string why;
};

// Face `face` of `b` unrolled: a grid on the surface laid out triangle by triangle keeping every edge's length, then
// a flat surface on the same (u, v) parameters fitted to it, so the face's trims fit it as they are.
UnrollResult unrollFace(const ON_Brep& b, int face, double tol);

// Shared with Squish: a flat single face with the trims of `face`, on a surface with the same (u, v) parameters fitted
// through Q (the grid us x vs laid out in the XY plane), with as few control points as keep within tol of it. Null when
// the flat surface cannot be made or cannot take the trims.
std::unique_ptr<ON_Brep> flatFaceThrough(const ON_BrepFace& face, const std::vector<double>& us, const std::vector<double>& vs,
                                         const std::vector<std::vector<ON_3dPoint>>& Q, double tol);

// UnrollSrf step two (docs/commands/unroll_srf_2.md): every face of `b` unrolled, and (unless `explode`) the faces put
// together along their shared edges, piece by piece outwards from the first face; a face that would overlap what is
// laid already is tried along another shared edge, else starts a piece of its own. Each piece is joined into one
// polysurface; the pieces lie in a row in the world XY plane from the origin. Curves on the faces are laid out with
// them (a curve crossing into another piece is cut there).
struct UnrollAllResult {
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    std::vector<std::unique_ptr<ON_Curve>> curves;
    int faces = 0, refused = 0, curvesSkipped = 0;
    double areaBefore = 0, areaAfter = 0, stretch = 0;
    // Card NODEGAP2: faces that are not developable are laid out approximately, never left out silently: cut into
    // `strips` strips (cutFaces faces) that each lay out nearly unstretched, else (trimmed faces) pressed flat with the
    // least stretch (squished). approxStretch: the most any length of those changed, as a share of it.
    int cutFaces = 0, strips = 0, squished = 0;
    double approxStretch = 0;
    std::string why;  // from a face that could not be unrolled
};
// `approximate` (the Unroll node): a face that is not developable is cut into strips or squished (above) instead of
// refused. The UnrollSrf command keeps refusing it and points to Squish.
UnrollAllResult unrollBrep(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, bool explode, double tol, bool approximate = false);

}  // namespace dn
