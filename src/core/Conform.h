// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card BASE-A (docs/commands/base_surface.md): details conformed to a guide (a base surface). A detail (a SubD, a mesh, a
// curve, a surface or polysurface) is put onto the guide, along the nearest point or a direction, at an offset along the
// guide's normal, and follows the guide when it changes: each point is bound to the guide as it was when the layer was
// made (a triangle of its tessellation, where in that triangle, and its height above it) and taken to the same place on
// the guide as it is now. So when the base surface is edited (points moved, scaled, its proportions changed) the details
// keep their place on it and take its curvature, without being re-projected from scratch. When the guide's topology
// changed (its tessellation differs) the point is projected onto the new guide directly.
//
// Used by the modifier stack's Conform layer (core/Modifiers.h), the ConformTo command and the Conform node.
// No Qt.

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
class TriangleTree;
using ObjectId = std::uint64_t;

// A guide's surface as triangles with smooth normals, in a tree (made once per guide geometry and kept while it lives).
struct ConformGuide {
    std::vector<ON_3dPoint> points;
    std::vector<ON_3dVector> normals;  // per point, unit
    std::vector<std::array<int, 3>> triangles;
    std::shared_ptr<TriangleTree> tree;
    double diagonal = 0;
    bool fromSubD = false;
    int level = 0;  // a SubD guide: the subdivision level of its limit mesh
    // Whether `o`'s triangles are the same ones moved (a point of one maps to the other).
    bool sameTopology(const ConformGuide& o) const { return triangles.size() == o.triangles.size() && points.size() == o.points.size(); }
};
// The guide for a geometry (a SubD's limit surface, a mesh, a surface or polysurface meshed finely); null for anything
// else (a curve, a point). Cached by the geometry's address while it is alive.
std::shared_ptr<const ConformGuide> conformGuideOf(const std::shared_ptr<const ON_Geometry>& g);

struct ConformSettings {
    bool alongDirection = false;          // Method=Direction: along `direction` (both ways), else to the nearest point
    ON_3dVector direction = -ON_3dVector::ZAxis;
    bool keepHeight = false;              // Height=Keep: the point keeps its height above the guide (+ offset)
    bool relief = false;                  // Height=Relief: the detail laid on the guide keeping its own relief: its
                                          // lowest point on the guide (+ offset), the rest as high above it as before
    double offset = 0;                    // along the guide's normal (negative: in)
    double amount = 1;                    // 0..1
    double reach = 0;                     // points further than this from the guide do not move (fading to 2x); 0: any
    double falloff = 0;                   // a band this wide along the detail's open border fades to no move; 0: none
    bool limitSurface = true;             // a SubD: its smooth (limit) surface put on the guide, not its control points
};

// What one point is bound to on a guide.
struct ConformBinding {
    int triangle = -1;
    double b0 = 1, b1 = 0, b2 = 0;  // where in the triangle
    double height = 0;              // above the guide, along its normal
};
ConformBinding conformBind(const ConformGuide& g, const ON_3dPoint& p, const ConformSettings& s);
// The point and normal at a binding (on `g`, whose triangles must be the bound guide's).
void conformAt(const ConformGuide& g, const ConformBinding& b, ON_3dPoint& point, ON_3dVector& normal);

struct ConformStats {
    int points = 0;      // points moved
    double maxMove = 0;  // the largest move
    bool followed = false;  // bound to the guide as it was and taken to the guide as it is (else projected directly)
};
// `in` conformed: bound on `bound` (the guide when the layer was made), placed on `shape` (the guide now; may be the same).
// Null with `why` when it cannot be done.
std::unique_ptr<ON_Geometry> conformGeometry(const ON_Geometry& in, const ConformGuide& bound, const ConformGuide& shape, const ConformSettings& s,
                                             double tol, std::string& why, ConformStats* stats = nullptr);

// Called by Document::replace: the Conform layers whose guide is object `id` take its new shape and are worked out again.
void conformAfterReplace(Document& doc, ObjectId id);

}  // namespace dn
