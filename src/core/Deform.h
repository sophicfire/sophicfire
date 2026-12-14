// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Bend, Twist, Taper (docs/commands/bend_twist_taper.md): deforming space, and the objects in it.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <opennurbs.h>

namespace dn {

// Where each point of space goes.
using Morph = std::function<ON_3dPoint(const ON_3dPoint&)>;
// Planes across which a morph has a kink (Stretch). Curves and surfaces get a knot of full multiplicity where they cross
// one along a parameter line, so each side is followed on its own instead of by points crowding toward the kink. When
// the morph is exactly a linear transform between the planes (`affineAt`: the one at a point), polysurfaces are cut along
// the planes instead and each face transformed by its own: exact, with no points added.
struct Creases {
    std::vector<ON_Plane> planes;
    std::function<ON_Xform(const ON_3dPoint&)> affineAt;
    bool empty() const { return planes.empty(); }
};

// The spine from `start` to `end` bent into an arc that starts along it and passes through `through`. `straight`: past the
// end the shape goes on straight along the arc's last direction instead of bending on. `symmetric`: the part before the
// start bends the same way. Identity if `through` is in line with the spine.
Morph bendMorph(const ON_3dPoint& start, const ON_3dPoint& end, const ON_3dPoint& through, bool straight, bool symmetric);
// Turning about the axis from `start` (0) to `end` (`angle`, radians), evenly; past the ends as at the ends unless `infinite`.
Morph twistMorph(const ON_3dPoint& start, const ON_3dPoint& end, double angle, bool infinite);
// Sizes across the axis going from r0 at `start` to r1 at `end`; with `flat` only along `flatDirection` (across the axis).
Morph taperMorph(const ON_3dPoint& start, const ON_3dPoint& end, double r0, double r1, bool flat, const ON_3dVector& flatDirection,
                 bool infinite);
// Stretch (docs/commands/shear_stretch.md): along the axis from `start`, nothing before it moves, the part up to `end`
// is stretched evenly to `newLength`, and everything past `end` moves along by the difference.
Morph stretchMorph(const ON_3dPoint& start, const ON_3dPoint& end, double newLength);
// Its kinks: the planes square to the axis at both ends, and the linear transform on each side.
Creases stretchCreases(const ON_3dPoint& start, const ON_3dPoint& end, double newLength);

// ArrayCrv (docs/commands/array_crv.md): how the copies sit along `path` (from its end when `fromEnd`).
// Freeform: they turn with the curve, in frames that turn as little as they can (as Flow's); Roadlike: they
// turn only about the construction plane's normal, following the curve's heading in the plane; None:
// they only move.
enum class ArrayOrient { Freeform, Roadlike, None };
// Lengths along a curve `length` long where `count` copies go: first at the start, then evenly to the end
// (a closed curve: evenly round it, the start not repeated). With `distance` > 0 instead: every `distance`
// as far as the curve goes. Empty when there would be fewer than two.
std::vector<double> arrayStations(double length, bool closed, int count, double distance);
// For each length along the path, the transform taking an object placed by the path's start to its place
// there. Empty if the path has no length.
std::vector<ON_Xform> arrayAlongCurve(const ON_Curve& path, bool fromEnd, const std::vector<double>& lengths,
                                      ArrayOrient orient, const ON_Plane& cplane);

// ArraySrf, ArrayCrvOnSrf (docs/commands/array_srf.md): copies standing on a surface.
// A place on a face: its point, the face's outward normal there (as Dir shows it) and the way the copy faces.
struct SurfaceSpot {
    double u = 0, v = 0;
    ON_3dPoint p;
    ON_3dVector normal, heading;
};
// The object's own forward for its `up`: the construction plane's x squared to up (its y when x lies along up).
ON_3dVector forwardFor(const ON_3dVector& up, const ON_Plane& cplane);
// Takes an object standing at `base` with `up` and `forward` to `spot`: base to the point, up to the normal, forward
// to the heading (squared to the normal).
ON_Xform standOn(const ON_3dPoint& base, const ON_3dVector& up, const ON_3dVector& forward, const SurfaceSpot& spot);
// `nu` x `nv` places spread evenly over the face's surface parameters, heading along u: an open direction from edge
// to edge, a closed one round without repeating the seam. Places outside the face's trims are left out, and so are
// places falling on one already there (a sphere's pole).
std::vector<SurfaceSpot> surfaceGrid(const ON_BrepFace& face, int nu, int nv, double tol);
// Places along `curve` (from its end when `fromEnd`) at these lengths, on the face nearest the curve, heading along
// the curve. Empty, with `offFace` set, when the curve strays from the face by more than `tol` * 10.
std::vector<SurfaceSpot> spotsAlongCurve(const ON_BrepFace& face, const ON_Curve& curve, bool fromEnd,
                                         const std::vector<double>& lengths, double tol, bool& offFace);

// Flow (docs/commands/flow.md): from a base curve to a target curve, each from the end given. Each point keeps its
// distance along the base curve (scaled to the target's length with `stretch`) and its offset from it, measured in
// frames that turn as little as they can along each curve. Both start frames have their second axis on the same side as
// seen from the construction plane. Past the base curve's ends, points go on straight along the end's direction.
class CurveFlow {
public:
    CurveFlow(const ON_Curve& base, bool baseFromEnd, const ON_Curve& target, bool targetFromEnd, bool stretch,
              const ON_Plane& cplane);
    bool ok() const { return m_ok; }
    Morph morph() const;
    // The move and turn that takes a whole object, located by `at`, to its place (Rigid).
    ON_Xform rigid(const ON_3dPoint& at) const;

    struct Frame {
        ON_3dPoint p;
        ON_3dVector t, n, b;
    };
    // A smooth function through samples (a natural cubic spline): the flow has to be smooth everywhere, or the points
    // added to follow it chase its kinks.
    struct Spline {
        std::vector<double> x, y, m;  // m: second derivatives at the samples
        void fit(std::vector<double> xs, std::vector<double> ys);
        double operator()(double at) const;
    };
    struct Path {
        std::unique_ptr<ON_Curve> curve;
        double length = 0;
        bool closed = false;
        std::vector<double> params;  // at evenly spaced lengths
        std::vector<Frame> frames;
        Spline paramAt, lengthAt, nx, ny, nz;  // parameter by length, length by parameter, the frame's second axis by length
        Frame at(double s) const;    // anywhere; past the ends straight on (a closed path goes round)
    };

private:
    // Where a point is on the base path: its length along it and its offset in that frame.
    void locate(const ON_3dPoint& x, double& s, double& a, double& b) const;
    Frame targetFrame(double s) const;
    std::shared_ptr<Path> m_base, m_target;
    bool m_stretch = false, m_ok = false;
};

// FlowAlongSrf (docs/commands/flow_along_srf.md): from a base surface onto a target surface. A point keeps where it is
// on the base surface, as a share of its parameter ranges, and its height along the normal (none with `constrain`).
// `baseCorner` and `targetCorner` (0..3: u at its start or end, v at its start or end: bit 0 u, bit 1 v) are put
// together; the two directions from them are paired the way that turns least. Past the base's edges, points go on
// straight along the surface's directions there.
class SurfaceFlow {
public:
    // `baseFlipped`, `targetFlipped`: the faces' fronts are against the surfaces' normals (a face's m_bRev).
    SurfaceFlow(const ON_Surface& base, int baseCorner, const ON_Surface& target, int targetCorner, bool constrain,
                bool baseFlipped = false, bool targetFlipped = false);
    Morph morph() const;
    ON_Xform rigid(const ON_3dPoint& at) const;  // the move and turn of a whole object located by `at` (Rigid)
    bool swapped() const { return m_swap; }

    // The corner of a surface nearest a point.
    static int cornerNear(const ON_Surface& s, const ON_3dPoint& p);

private:
    ON_3dPoint map(const ON_3dPoint& x) const;
    std::shared_ptr<const ON_Surface> m_base, m_target;
    int m_baseCorner = 0, m_targetCorner = 0;
    bool m_swap = false, m_constrain = false;
    double m_baseSide = 1, m_targetSide = 1;
};

struct Deformed {
    std::unique_ptr<ON_Geometry> geometry;
    int added = 0;    // control points added to follow the deformation
    bool capped = false;  // some part reached the most points allowed before it was within the tolerance
    std::string why;  // when there is no result
};

// `g` deformed. Curves and surfaces get points where they need them to stay within `tol` of the exact deformation
// (`tol` 0: the control points are just moved, for a quick preview). Breps are deformed face by face, edges remade.
Deformed deform(const ON_Geometry& g, const Morph& m, double tol, const Creases& creases = {});

}  // namespace dn
