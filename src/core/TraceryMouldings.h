// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 48A (docs/commands/arches_mouldings.md): moulding profiles as construction step graphs (core/Tracery.h), each
// member by a fixed construction in module units, members stacked into one closed section (a `loop` product: an
// ordinary closed planar curve, its graph kept), and a section swept along any curve into a solid.
//
// The section is drawn in its own plane: x is the projection (outwards from the wall, the back of the moulding at
// x = 0), y the height. Members are stacked from the bottom up; each starts where the one below ends, after a level
// step out (or in) of `step` modules:
//   fillet, band   a flat vertical face (a narrow listel; a broad fascia or corona)
//   bevel          a chamfer at 45 degrees, out as far as it rises
//   ovolo          a convex quarter circle (centre above the start), out and up by its radius
//   cavetto        a concave quarter circle (centre out from the start)
//   cyma_recta     convex below turning (tangent) into concave above: out and up by twice its radius
//   cyma_reversa   concave below turning (tangent) into convex above
//   torus          a convex half circle standing out from the face (rises twice its radius, back to the same line)
//   scotia         a hollow of two quarter circles, the lower one larger (2/3 of the height), tangent at the deepest point
// The section closes along the top back to the wall, down the wall and along the bottom.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Tracery.h"

namespace dn::tracery {

struct MouldingMember {
    std::string kind;    // one of mouldingKinds()
    double height = 0;   // in modules (0: the kind's usual)
    double step = 0;     // the level step before it, in modules (+ out, - in)
};

const std::vector<std::string>& mouldingKinds();
// "cornice" and "base" (stacks), and each member alone.
const std::vector<std::string>& mouldingProfiles();
std::string canonicalMoulding(const std::string& name);  // kinds and profiles as people write them; empty: none
double usualHeight(const std::string& kind);             // in modules
// A stack written "kind[:height[:step]],..." (heights and steps in modules), or a profile's name.
bool readStack(const std::string& text, std::vector<MouldingMember>& out, std::string* why = nullptr);
std::string stackText(const std::vector<MouldingMember>& members);
std::string profileStack(const std::string& profile);  // the stack a named profile is, empty for none

struct MouldingSpec {
    std::string profile = "cornice";  // a named profile, or "custom" with `stack`
    std::string stack;                // overrides the profile when given
    double module = 10;               // the module, in model units
    Vec2 at;                          // the section's origin: the wall at its bottom
};
std::optional<std::string> mouldingText(const MouldingSpec& s, std::string* why = nullptr);
// Products: each member's faces (m<i>a, m<i>b ...), the steps between them, the closing lines, and `section`, the loop.
std::optional<Graph> mouldingGraph(const MouldingSpec& s, const std::string& name, std::string* why = nullptr);
// The section's height and projection (in model units) once worked out; nothing when the loop failed.
struct SectionSize {
    double height = 0, projection = 0;
};
std::optional<SectionSize> sectionSize(const Graph& g, const Evaluation& e);

// The plane a section stands in at the start of `path`: its origin on the path, x out to one side of the path
// (`left` of its direction, as seen from `up`), y up. False when the path has no direction there or runs along `up`.
bool sectionPlaneAt(const ON_Curve& path, bool left, const ON_3dVector& up, ON_Plane& out);
// The section (a closed planar curve) swept along `path` (Sweep1, upright by `up`), capped at open ends: a closed
// solid. Empty with why when it cannot be made.
std::unique_ptr<ON_Brep> sweepSection(const ON_Curve& section, const ON_Curve& path, const ON_3dVector& up, double tol, std::string* why = nullptr);

}  // namespace dn::tracery
