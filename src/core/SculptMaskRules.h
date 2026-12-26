// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SCULPT-AI-G (docs/commands/sculpt_ai.md, section 9): masks made by rule, and the mask's own operations.
//
// A mask holds points still while the brushes work beside them (core/Sculpt.h: one value a point, 0 free to 1 held).
// Until now it was painted, or made by cavity. Here one command covers a whole part by a rule in the model's own terms:
// by the surface's curvature (a radius, model units), by the way it faces (a direction and an angle), by a range
// (along an axis, or of the distance from a point, a curve or a plane), by a face group, inside a box or a ball. A
// rule's result replaces the mask, is added to it, taken from it, or kept only where both are (MaskMode). The mask as a
// whole can be grown or shrunk by a distance, feathered over a width (model units) and made sharp again, and the masked
// part can be made a new object with a thickness.
//
// Every rule is a number at each point saying how far inside the rule's part the point lies. A point all of whose
// neighbours are on its own side gets 0 or 1; a point at the border gets the share of its own patch of the surface
// (half way to each neighbour) that lies inside, so the mask's area is right to well within an edge's width however the
// border runs across the faces.
//
// All of it works on the object's sculpt net (a mesh's points, a SubD's control points where they show on the smooth
// surface, a surface's control points), so it holds for whatever Sculpt takes.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Sculpt.h"
#include "opennurbs.h"

namespace dn {

enum class MaskMode { Replace, Add, Subtract, Intersect };

// An object as the rules see it: its net, each point's share of the area, the whole area.
struct MaskSurface {
    SculptNet net;
    std::vector<double> pointArea;
    double area = 0;
    double edge = 0;  // the mean edge length
};
std::optional<MaskSurface> maskSurfaceOf(const ON_Geometry& g);

// What a mask covers (values per net point).
struct MaskReport {
    int points = 0;         // the object's points
    int masked = 0;         // held by a half or more
    int partly = 0;         // of those and the others: with a value strictly between 0 and 1
    double area = 0;        // the object's area
    double maskedArea = 0;  // the values weighed by each point's share of the area
    ON_BoundingBox box;     // of the points held by a half or more, where they show on the surface
};
MaskReport maskReport(const MaskSurface& s, const std::vector<float>& mask);
// The report in words: "120 of 3202 points masked, 6.7% of the area (84.2 of 1256.6), the masked part 10 x 10 x 1.34
// from -5,-5,8.66 to 5,5,10", or "nothing is masked (3202 points)".
std::string maskReportText(const MaskReport& r);

// ---- rules: a value per net point, 0..1

enum class MaskCurvature { Convex, Concave, Flat };
// Convex: the surface bulges out there with a radius of curvature of `radius` or less (its tighter bend). Concave: it
// is hollow that tightly. Flat: it bends less tightly than `radius` both ways.
std::vector<float> maskByCurvature(const MaskSurface& s, MaskCurvature kind, double radius);
// The surface faces within `degrees` of `direction`.
std::vector<float> maskByNormal(const MaskSurface& s, const ON_3dVector& direction, double degrees);
// `value` at each point (a coordinate, a distance) lies between `from` and `to` (either may be left out).
std::vector<float> maskByRange(const MaskSurface& s, const std::vector<double>& value, const std::optional<double>& from, const std::optional<double>& to);
// The values for maskByRange: along a world axis (0 x, 1 y, 2 z); the distance from a point; from a curve; the signed
// distance from a plane (along its normal).
std::vector<double> maskValuesAlongAxis(const MaskSurface& s, int axis);
std::vector<double> maskValuesFromPoint(const MaskSurface& s, const ON_3dPoint& p);
std::vector<double> maskValuesFromCurve(const MaskSurface& s, const ON_Curve& c);
std::vector<double> maskValuesFromPlane(const MaskSurface& s, const ON_Plane& plane);
std::vector<float> maskByBox(const MaskSurface& s, const ON_3dPoint& min, const ON_3dPoint& max);
std::vector<float> maskBySphere(const MaskSurface& s, const ON_3dPoint& centre, double radius);
// The faces of these Polygroups groups (a mesh's or a SubD's); empty with `why` when the object has no groups, or none
// of these.
std::vector<float> maskByGroups(const ON_Geometry& g, const MaskSurface& s, const std::vector<int>& groups, std::string& why);

std::vector<float> maskCombined(const MaskSurface& s, const std::vector<float>& old, const std::vector<float>& rule, MaskMode mode);

// ---- the mask as a whole

// Grown by `distance` (model units, measured across the surface from the mask's border; negative: shrunk).
std::vector<float> maskGrown(const MaskSurface& s, const std::vector<float>& mask, double distance);
// Its border made a ramp `width` wide (half of it each side of the border).
std::vector<float> maskFeathered(const MaskSurface& s, const std::vector<float>& mask, double width);
// Its border made as sharp as the points allow (one edge wide).
std::vector<float> maskSharpened(const MaskSurface& s, const std::vector<float>& mask);

// The object with this mask (values per net point); null when it could not be made.
std::unique_ptr<ON_Geometry> withNetMask(const ON_Geometry& g, MaskSurface& s, const std::vector<float>& mask);

// The masked part of a mesh (its faces whose corners are all held by a half or more) as a new mesh with a thickness:
// that part of the surface, a copy of it `thickness` along the normals (negative: inwards), and a wall round the border.
// Null with `why` (nothing masked, not a mesh).
std::unique_ptr<ON_Mesh> maskExtracted(const ON_Geometry& g, double thickness, std::string& why);

}  // namespace dn
