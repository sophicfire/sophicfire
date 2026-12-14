// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Lengths, areas and volumes (docs/commands/measure.md).
// Areas and volumes are integrated over the exact surfaces, not over a mesh. Each face's trimmed domain
// is turned into an integral along its trim curves (Green's theorem), so trims of any shape are followed
// exactly; every piece stays within one knot span, where the integrand is smooth.

#include "opennurbs.h"

namespace dn {

struct Measured {
    double value = 0;
    double error = 0;  // estimated: how far apart two integrations of different order came out
};

Measured brepArea(const ON_Brep& b);
// Card 77L: an area to compare faces by (which is larger, what share of the whole), exact to about a millionth of the
// size on ordinary faces and to several figures on heavy ones, where brepArea can take seconds a face (a groove cut from
// 800 points) and reading the features or naming the parts after every command took longer than the command.
double brepAreaQuick(const ON_Brep& b);
// The volume a closed polysurface encloses (positive whichever way its faces point).
Measured brepVolume(const ON_Brep& b);
// DrawCut follow-up 2: to `relative` of the box's diagonal cubed (1e-9 above; DrawCut's report uses 1e-7: a trimmed
// NURBS cut many times took seconds).
Measured brepVolume(const ON_Brep& b, double relative);
// The area inside a closed planar curve; false when the curve is open or not planar within `tolerance`.
bool enclosedArea(const ON_Curve& c, double tolerance, Measured& out);
double meshArea(const ON_Mesh& m);
// The volume a closed, consistently oriented mesh encloses.
double meshVolume(const ON_Mesh& m);

// First and second moments (docs/commands/centroids_moments.md) of an area (over dA) or a volume (over dV), about the
// world origin: size = the area or volume, first = the integral of p, second[i][j] = the integral of p_i p_j.
struct MassProperties {
    double size = 0, sizeError = 0;
    ON_3dVector first = ON_3dVector::ZeroVector;
    double firstError = 0;
    double second[3][3] = {};
    double secondError = 0;
    ON_3dPoint centroid() const;
    double centroidError() const;  // the largest of the three coordinates'
    // Several objects taken together.
    void add(const MassProperties& o);
};

MassProperties brepAreaProperties(const ON_Brep& b);
// Of the volume a closed polysurface encloses.
MassProperties brepVolumeProperties(const ON_Brep& b);
// Of the area inside a closed planar curve; false as enclosedArea.
bool curveAreaProperties(const ON_Curve& c, double tolerance, MassProperties& out);
MassProperties meshAreaProperties(const ON_Mesh& m);
MassProperties meshVolumeProperties(const ON_Mesh& m);

// The usual figures from them: about the world axes (Ixx = the integral of y^2 + z^2 ...), the product moments (the
// integrals of xy, yz, zx), about axes through the centroid parallel to the world's, radii of gyration about those,
// and the principal moments with their axes (largest first).
struct Inertia {
    double world[3] = {}, product[3] = {}, centroid[3] = {}, radii[3] = {}, principal[3] = {};
    ON_3dVector axes[3];
};
Inertia inertiaOf(const MassProperties& m);

}  // namespace dn
