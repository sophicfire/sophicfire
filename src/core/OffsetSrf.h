// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetSrf (docs/commands/offset_srf.md): surfaces moved along their normals; thickened into solids.

#include <functional>
#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

// The surface moved `d` along its normal at every point, in the same (u, v) parameters (so trims carry
// over). Planes, spheres and cylinders give exact results; other surfaces a cubic NURBS fitted within
// tol / 2. Null, with `why`, when it folds over (moving inwards farther than the surface's bend radius)
// or cannot be fitted.
std::unique_ptr<ON_Surface> offsetSurface(const ON_Surface& s, double d, double tol, std::string& why);
// Card 34D (docs/commands/ai_freeform.md, gap 6): when the fit within tol / 2 cannot be reached (a surface of many spans
// in a model with a very small tolerance), offsetSurface fits within up to 0.1 % of the distance instead and says so
// here (empty when the tolerance was kept); this thread's last offsetSurface (offsetFace, offsetSolid) call.
std::string lastOffsetFitNote();

// A single surface (one face, trimmed or not) offset by `d` along the side it shows (its reversal
// applied, as Dir draws it). Null, with `why`, on failure.
std::unique_ptr<ON_Brep> offsetFace(const ON_Brep& b, double d, double tol, std::string& why);

// VariableOffsetSrf (docs/commands/variable_surfaces.md): the same with the distance changing over the surface,
// `dist(u, v)` in the surface's own parameters (for the side it shows). Always fitted (within tol / 2).
std::unique_ptr<ON_Surface> offsetSurfaceVarying(const ON_Surface& s, const std::function<double(double, double)>& dist,
                                                 double tol, std::string& why);
std::unique_ptr<ON_Brep> offsetFaceVarying(const ON_Brep& b, const std::function<double(double, double)>& dist, double tol,
                                           std::string& why);

// The solid between the offsets at d1 and d2 (d1 < d2; 0 is the surface itself): both faces, joined by
// walls along the open edges; a closed surface gives a hollow shell. Normals out. Null, with `why`.
std::unique_ptr<ON_Brep> offsetSolid(const ON_Brep& b, double d1, double d2, double tol, std::string& why);

// Card 77I (batch58_plan 58K/58L): a loose offset, for a surface bending tighter than the distance (a twisted band):
// each control point moved `d` along the normal at its Greville point (the side the face shows), trims kept. Not an
// exact offset (off by up to about d - d cos of the turn between control points) but a ruled band stays ruled and does
// not fold. Null, with `why`, when even it turns over.
std::unique_ptr<ON_Brep> offsetFaceLoose(const ON_Brep& b, double d, double tol, std::string& why);
// offsetSolid with loose offsets (a single face).
std::unique_ptr<ON_Brep> offsetSolidLoose(const ON_Brep& b, double d1, double d2, double tol, std::string& why);

// The single-face brep `b` with its surface replaced by `s` in the same (u, v) parameters: trims kept,
// edges and vertices remade on the new surface (fitted within tol / 2). Null on failure.
std::unique_ptr<ON_Brep> replaceSurface(const ON_Brep& b, std::unique_ptr<ON_Surface> s, double tol);
// The same when `s` runs on other parameters: `map` gives its (u, v) for a point (u, v) of the old surface, and
// the trims are remade to follow (within tol / 2 in space).
std::unique_ptr<ON_Brep> replaceSurfaceRemapped(const ON_Brep& b, std::unique_ptr<ON_Surface> s,
                                                const std::function<ON_2dPoint(double, double)>& map, double tol);

}  // namespace dn
