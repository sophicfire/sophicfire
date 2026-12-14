// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Differential growth and growth ribbons (batch 18, docs/commands/differential_growth.md).
//
// GrowthSim grows a chain of points in a plane (2D coordinates): neighbours pull together and line up, every point
// pushes away the points near it, and a segment longer than InsertDistance gets a new point in its middle, so the line
// keeps getting longer and folds up like coral. Written in C++ after the user's own differential-growth-v7 (its
// parameters and defaults), with what it lacked: any seed (open or closed), a boundary, obstacles, fixed ends, and a
// segment-against-segment check after every step so the line never passes through itself or a wall.
//
// growthRibbon: a strip standing on a planar curve whose top edge waves in and out (two sine waves along the length,
// smaller where the curve bends tightly), lofted into one surface.

#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct GrowthParams {
    double insertDistance = 5.0;   // a segment longer than this gets a point in its middle
    double repulsionRadius = 25.0;
    double repulsion = 1.8;
    double attraction = 0.8;       // pull towards the two neighbours
    double alignment = 0.5;        // pull towards the middle of the two neighbours (smoothing)
    double damping = 0.3;
    double maxVelocity = 2.0;
    int stepsPerFrame = 5;
    int growEvery = 3;             // frames between growth steps
    int maxPoints = 5000;
    bool fixEnds = true;           // an open line's two ends stay where they are
    std::uint32_t seed = 1;        // the small jitter of new points: the same input grows the same way
};

enum class DisturbMode { Push, Pull, Pinch };

// Whether a chain of points crosses (or touches) itself anywhere but between neighbouring segments.
bool polylineSelfIntersects(const std::vector<ON_2dPoint>& pts, bool closed);

class GrowthSim {
public:
    GrowthSim(std::vector<ON_2dPoint> seed, bool closed, const GrowthParams& params);

    const GrowthParams& params() const { return m_p; }
    void setParams(const GrowthParams& p);
    // Walls: the line is kept inside the boundary's loops (even-odd: a loop inside another is a hole) and off the
    // obstacles' chains. False (and nothing changed) when the line as it is now crosses them or lies outside.
    bool setWalls(const std::vector<std::vector<ON_2dPoint>>& boundary,
                  const std::vector<std::pair<std::vector<ON_2dPoint>, bool>>& obstacles);
    bool insideBoundary(const ON_2dPoint& p) const;

    // One frame: stepsPerFrame physics steps (with the disturbance, when on), and a growth step every growEvery frames.
    void frame();
    void physicsStep();
    void grow();
    // The drag brush (applied inside every physics step while on).
    void setDisturb(bool on, const ON_2dPoint& at = ON_2dPoint::Origin, DisturbMode mode = DisturbMode::Push,
                    double radius = 60, double strength = 15);
    bool disturbing() const { return m_disturbOn; }

    const std::vector<ON_2dPoint>& points() const { return m_pts; }
    bool closed() const { return m_closed; }
    int count() const { return int(m_pts.size()); }
    int generation() const { return m_gen; }
    int frames() const { return m_frame; }
    bool growthDone() const { return count() >= m_p.maxPoints; }
    // No point moves faster than a hundredth of a unit per step, growth has stopped and nothing disturbs it.
    bool settled() const { return growthDone() && !m_disturbOn && m_lastSpeed < 1e-2; }
    // Steps where a move was taken back because it would have crossed a segment or a wall (for the readout and tests).
    long reverted() const { return m_reverted; }

private:
    bool fixed(int i) const;
    void applyDisturbance();
    void separateOverlaps();
    // Takes back moves (to `prev`) until no segment crosses another or a wall.
    void resolveCrossings(const std::vector<ON_2dPoint>& prev);
    bool wallCrossed(const ON_2dPoint& a, const ON_2dPoint& b) const;

    GrowthParams m_p;
    std::vector<ON_2dPoint> m_pts, m_vel;
    bool m_closed = true;
    int m_gen = 0, m_frame = 0;
    std::mt19937 m_rng;
    double m_lastSpeed = 1e9;
    long m_reverted = 0;
    // The brush.
    bool m_disturbOn = false;
    ON_2dPoint m_disturbAt = ON_2dPoint::Origin;
    DisturbMode m_disturbMode = DisturbMode::Push;
    double m_disturbRadius = 60, m_disturbStrength = 15;
    // Walls: the boundary's and obstacles' segments.
    struct Seg {
        ON_2dPoint a, b;
    };
    std::vector<Seg> m_walls;
    std::vector<std::vector<ON_2dPoint>> m_boundary;
    // The walls in cells (`m_wallCell` wide from `m_wallLo`): the walls touching cell (i, j) are
    // m_wallItems[m_wallStart[j * m_wallNx + i] .. m_wallStart[j * m_wallNx + i + 1]).
    ON_2dPoint m_wallLo = ON_2dPoint::Origin;
    double m_wallCell = 12;
    int m_wallNx = 0, m_wallNy = 0;
    std::vector<int> m_wallStart, m_wallItems;
    template <class F>
    void wallsNear(double x0, double y0, double x1, double y1, F&& f) const;
    void buildWallGrid();
};

// The plane a curve lies in (within `tol`), its normal turned to the construction plane's side; a curve lying parallel to
// the construction plane gets the construction plane's axes (moved to it). A straight line: the plane through it most
// upright to the construction plane. False when the curve does not lie in one plane.
bool growthPlane(const ON_Curve& c, const ON_Plane& cplane, double tol, ON_Plane& out);
// Points along a curve in a plane's coordinates: a polyline's own vertices (`exact`), else points about `spacing` apart.
// A closed curve's last point (the first again) is left out.
std::vector<ON_2dPoint> planarSamples(const ON_Curve& c, const ON_Plane& plane, double spacing, bool exact);

// ---- Smooth curves through points, parameters evenly spaced (one per point), so curves through the same number of
// points share one knot vector: degree 3, closed ones periodic. Null with fewer than 3 (closed) or 2 points.
std::unique_ptr<ON_NurbsCurve> uniformInterpolation(const std::vector<ON_3dPoint>& pts, bool closed);

// A smooth curve (degree 3, closed ones periodic) through the points that stays within `tol` of the polyline through
// them: InterpCrv's interpolation, with a point put in the middle of every segment the curve strays from by more than
// `tol` (again, up to 8 rounds). `added`: how many were put in.
std::unique_ptr<ON_NurbsCurve> curveNearPolyline(const std::vector<ON_3dPoint>& pts, bool closed, double tol, int* added = nullptr);

// ---- GrowthRibbon.
struct RibbonParams {
    double height = 8;
    double waveAmplitude = 6, wavelength = 30;
    double wave2Amplitude = 2.5, wavelength2 = 12;
    double baseOffset = 1;
};

struct RibbonResult {
    std::unique_ptr<ON_Brep> brep;                    // one face, null with `why`
    std::unique_ptr<ON_NurbsCurve> bottom, top;       // its two long edges
    std::vector<ON_3dPoint> bottomPoints, topPoints;  // the points they pass through
    int repairs = 0;                                  // passes that shrank the waves where the top edge crossed itself
    std::string why;
};

// The ribbon on `pts` (in order; closed: the last joins the first) lying in `plane`: the bottom edge through them, the
// top edge `height` above along the plane's normal, offset in the plane along the curve's normal by baseOffset and two
// sine waves of the length along it, scaled by the curvature (flat parts up to 2.5 times, tight bends down to 0.4) and
// never more than 60% of the radius of curvature, smoothed; where the top edge would still cross itself the waves
// there are made smaller until it does not.
RibbonResult growthRibbon(const std::vector<ON_3dPoint>& pts, bool closed, const ON_Plane& plane, const RibbonParams& p);

// The points a curve gives the ribbon: a polyline's vertices, else points every `spacing` along it.
bool ribbonSamples(const ON_Curve& c, double spacing, std::vector<ON_3dPoint>& pts, bool& closed);

}  // namespace dn
