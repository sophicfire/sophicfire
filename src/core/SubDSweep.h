// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubD made from curves (docs/commands/subd_sweep_loft.md, docs/commands/subd_multipipe_friendly.md): SubDSweep1,
// SubDSweep2 and SubDLoft lay the points of the sections out as rings of control points and join them with four-sided
// faces; SubD-friendly curves (MakeSubDFriendly, SubDUnfriend, SelSubDFriendlyCrv) are uniform cubic curves whose control
// points are taken as they are.
//
// A section gives its points so: a SubD-friendly curve its control points, a polyline its corners, any other curve
// `pointCount` points evenly spaced along it. With `interpolate` (and some section a smooth curve) the control points
// are then moved so the smooth surface runs through the points laid out (the way the round SubD primitives are made).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Sweep.h"
#include "core/SubDNet.h"

namespace dn {

// ---- SubD-friendly curves

// The mark (an openNURBS user string on the curve) saying a curve was made SubD-friendly. Rhino reads it as an
// ordinary curve with a user string.
extern const wchar_t* const kSubDFriendlyKey;
// Marked, and still of the friendly kind: degree 3, not rational, knots evenly spaced (clamped at the ends of an open
// one, periodic for a closed one).
bool isSubDFriendly(const ON_Curve& c);
// How many control points MakeSubDFriendly suggests for a curve (from its own control points and its length).
int suggestedFriendlyPoints(const ON_Curve& c);
// MakeSubDFriendly: a uniform cubic curve with `points` control points fitted to `c` (least squares over many points
// along it; an open one keeps its end points), marked friendly. Null with `why` when it cannot be made.
std::unique_ptr<ON_NurbsCurve> subdFriendlyCurve(const ON_Curve& c, int points, std::string* why = nullptr);
// The control points that stand for the curve in a SubD (a closed one's without the repeated ones).
std::vector<ON_3dPoint> friendlyPoints(const ON_NurbsCurve& c);

// ---- sections

struct SectionPoints {
    std::vector<ON_3dPoint> pts;
    bool closed = false;
    bool control = false;  // the points are control points as they are (corners, a friendly curve's points)
};
SectionPoints sectionPoints(const ON_Curve& c, int pointCount);
// `count` points spaced evenly along the curve (a closed curve's from its start, not repeated at the end).
std::vector<ON_3dPoint> evenPoints(const ON_Curve& c, int count);

// ---- SubDSweep1, SubDSweep2, SubDLoft

enum class SubDEnd { None, Flat, Round };

struct SubDSweepOptions {
    int pathSegments = 8;  // faces along the path (a closed path: rings round it)
    int pointCount = 8;    // points taken from a smooth section
    SweepFrame frame = SweepFrame::Freeform;
    bool closed = false;   // the path (both paths; SubDLoft: the last section back to the first) goes round
    SubDEnd cap = SubDEnd::None;  // None or Flat: a face on each end (closed sections only), its edges creases
    bool interpolate = true;
    ON_3dVector up = ON_3dVector::ZAxis;  // Roadlike's up
};

struct SubDMade {
    std::unique_ptr<ON_SubD> subd;
    std::string error;  // why there is none
    std::string note;   // said along with the result (sections divided again ...)
    int rings = 0, ringPoints = 0;
};

SubDMade subdSweep1(const ON_Curve& path, const std::vector<const ON_Curve*>& sections, const SubDSweepOptions& o);
SubDMade subdSweep2(const ON_Curve& path1, const ON_Curve& path2, const std::vector<const ON_Curve*>& sections,
                    const SubDSweepOptions& o);
SubDMade subdLoft(const std::vector<const ON_Curve*>& sections, const SubDSweepOptions& o);

// Rings of points (each `closedRings` or open) joined into a net, ring to ring (and the last back to the first with
// `loop`); `cap` Flat puts a face on the first and last ring (closed rings, no loop) with creases round it. Faces face
// away from the rings' middles.
SubDNet netOfRings(const std::vector<std::vector<ON_3dPoint>>& rings, bool closedRings, bool loop, SubDEnd cap);
// The SubD of a net; with `fit` its control points moved so the smooth surface runs through the net's points.
// `fitOnly` (as long as the net's points), when given: only the points marked are fitted, the others stay control points.
std::unique_ptr<ON_SubD> subdOfNetFitted(const SubDNet& net, bool fit, std::string* why = nullptr,
                                         const std::vector<char>* fitOnly = nullptr);

}  // namespace dn
