// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 54B (docs/commands/batch54_plan.md, "54B 面上局部 SDF"): an SDF part worked into an ordinary object (a surface, a
// polysurface, a SubD or a mesh) only where a region field says, the rest of the object left exactly as it was.
//
// With S the object, P the SDF part, w the region's weight (a field object's value, 0 .. 1; no field: 1 everywhere) and
// op the smooth union / subtract / intersect with radius Blend:
//
//     f = d_S + w (op(d_S, d_P) - d_S)
//
// where w is 0 the surface is S's own. Two ways to make f's surface:
//   Displace  the surface moved along its normal to f's root within +-MaxDepth (the topology kept): a mesh's points (its
//             triangles split finer where the region is first), a single NURBS surface's control points (knots put in
//             where the region is, then each control point moved until the surface passes through the root at its
//             Greville point; the output is still a NURBS surface, the control points outside untouched). Polysurfaces
//             and SubD are meshed first (the output is a mesh).
//   Replace   card 54A's engine (core/SdfExact.h) with the object as an exact piece (leaf 0) and the region weight: the
//             object's own triangles kept outside, patches where f differs, stitched; it can change the topology (a hole,
//             a handle). Needs a closed object.
//   Auto      Displace where every point of the region has one root along its normal within MaxDepth, else Replace (and
//             the answer says why).
//
// No Qt. Answers in English (for the AI client).

#include <memory>
#include <string>

#include "opennurbs.h"
#include "core/Sdf.h"

namespace dn {

struct FieldDef;
class Document;

struct SdfRegionSettings {
    std::string mode = "Auto";  // Auto, Displace or Replace
    SdfOp op = SdfOp::Union;
    double blend = 0;
    double maxDepth = 0;        // how far along the normal a point may move (0: a quarter of the object's longest side)
    int resolution = 64;        // cells along the object's longest side: how fine the region is made (both modes)
    double tolerance = 0.001;
};

struct SdfRegionResult {
    std::unique_ptr<ON_Geometry> geometry;
    std::string mode;        // what was used: "Displace" or "Replace"
    std::string reason;      // why that one (Auto), or what it was asked
    std::string why;         // set when nothing came out
    int regionPoints = 0;    // points (control points) the part reached
    int moved = 0;           // of them, moved (Displace)
    double deviation = 0;    // largest |f| at the moved points (Displace) or the patches' points (Replace)
    bool outsideUnchanged = true;  // every point of the object the part cannot reach is in the result as it was
    int outsideChecked = 0;
    double seconds = 0;
    // "Displace (one root along every normal): 812 of 1630 points moved, deviation 1e-06, outside unchanged, 0.04 s"
    std::string text() const;
};

// `part`: the SDF object (its tree put in the model by its toWorld). `mask`: the region (null: everywhere).
SdfRegionResult sdfRegionApply(const ON_Geometry& base, const SdfObject& part, const FieldDef* mask, const SdfRegionSettings& s);

// Document::replace's hook: the SdfRegion layers whose Part is this object follow it (its new tree taken, the stack
// worked out again).
void sdfRegionAfterReplace(Document& doc, std::uint64_t id);

}  // namespace dn
