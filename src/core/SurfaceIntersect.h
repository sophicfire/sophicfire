// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Where surfaces meet: intersection curves of two surfaces / polysurfaces, and points where a curve
// pierces them. See docs/commands/boolean.md (step one). Written from the general method: seeds where
// patches overlap, then tracing the curve along both surfaces with Newton corrections.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SurfaceHits {
    std::vector<std::unique_ptr<ON_Curve>> curves;  // joined where they meet; closed loops closed
    std::string warning;                            // e.g. surfaces touching tangentially somewhere
};
// Intersection curves of two breps (every face of one against every face of the other), each curve on
// both within `tol`. Faces lying in the same plane give no curve (their overlap is not a curve).
SurfaceHits intersectBreps(const ON_Brep& a, const ON_Brep& b, double tol);

// Where two breps cut each other, face by face: each piece lies on face `faceA` of the first brep and
// face `faceB` of the second, with its curve in space and in each face's (u, v) (the trims a split
// along it needs; all three agree within tol). Not joined across faces.
struct FaceCut {
    int faceA = -1, faceB = -1;
    std::unique_ptr<ON_Curve> curve, uvA, uvB;
};
struct BrepCuts {
    std::vector<FaceCut> cuts;
    std::string warning;
};
BrepCuts cutsBetween(const ON_Brep& a, const ON_Brep& b, double tol);

// While one of these lives (on its thread), two flat faces with straight edges are crossed by working the line out instead
// of tracing it. For joining solids of flat faces only (leaning blades at grazing angles). Not used everywhere: a surface
// trimmed exactly on another's plane then has its edge lying in that plane, and what cuts along it is left to the tracing,
// which finds nothing there (two planes trimming each other, a split line kept through a push).
class WorkedOutCrossings {
public:
    explicit WorkedOutCrossings(bool on);
    ~WorkedOutCrossings();
    WorkedOutCrossings(const WorkedOutCrossings&) = delete;
    WorkedOutCrossings& operator=(const WorkedOutCrossings&) = delete;

private:
    bool m_was;
};

// Points where a curve meets a brep's faces (within their trims).
std::vector<ON_3dPoint> intersectCurveBrep(const ON_Curve& c, const ON_Brep& b, double tol);

// A smooth curve through points (cubic; a straight line when they lie on one). Closed: the points form
// a loop (the first is not repeated at the end).
std::unique_ptr<ON_Curve> curveThrough(const std::vector<ON_3dPoint>& points, bool closed);

}  // namespace dn
