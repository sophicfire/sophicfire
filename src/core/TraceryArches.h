// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 48A (docs/commands/batch48_rule_geometry.md, docs/commands/arches_mouldings.md): arches and the Ionic volute as
// construction step graphs (core/Tracery.h). Nothing here is a free curve: each arch is a block of compass-and-straightedge
// steps on its two springings A and B (span) and a few numbers (rise, how far the centres sit), its arcs meet tangent (G1)
// wherever the type's construction says so, and the whole block can be read, changed step by step and dragged (47B):
// drag B to change the span, the rise grip (an `apex` step) to change the rise, a centre along the springing line.
//
//   semicircular   one half circle struck from the middle of the span
//   equilateral    two arcs struck from the springings, radius = span (the rise follows: span * sqrt(3)/2)
//   lancet         two arcs struck from centres outside the span (radius = Ratio * span, Ratio > 1)
//   drop           two arcs struck from centres inside the span (Ratio between 1/2 and 1)
//   segmental      one arc less than a half circle through the springings and the crown (rise < span/2)
//   three-centred  the basket handle: two small springing arcs and one large crown arc, tangent where they meet
//   five-centred   three radii a side growing towards the crown (an ellipse-like curve), every joint tangent
//   ogee           a convex lower arc reversing (tangent) into a concave upper arc, the two upper arcs meeting in a point
//   tudor          four-centred: a small springing arc turning (tangent) into a long flat arc, meeting in a low point
//
// The Ionic volute: quarter circles chained on tangently, their centres stepping round a small square spiral that
// closes on the eye; each quarter's step shrinks by the same factor (Ratio per turn), and the last arc meets the eye
// circle tangent. Our own constructions and code; textbooks only as ideas.

#include <optional>
#include <string>
#include <vector>

#include "core/Tracery.h"

namespace dn::tracery {

struct ArchSpec {
    std::string type = "equilateral";
    double span = 100;
    double rise = 0;    // 0: the type's usual rise (semicircular and equilateral: fixed by the type)
    double ratio = 0;   // lancet, drop: the radius as a multiple of the span; tudor: the upper arcs' radius over the one that
                        // would make the arch round-topped (> 1: pointed); 0: usual
    double lower = 0;   // ogee, tudor: the lower (springing) arcs' radius / span; 0: usual
    double depth = 0;   // the arch ring (the voussoirs' depth, outwards): > 0 adds the extrados and closes the ring
    Vec2 at;            // the left springing
    double angle = 0;   // the springing line's direction (degrees; 0: level)
};

// The types, in the order of the comparison sheet; `canonicalArchType` reads the names people write ("pointed",
// "basket", "four-centred", "3", "Tudor" ...), empty when it is none.
const std::vector<std::string>& archTypes();
std::string canonicalArchType(const std::string& name);
// The rise an arch of this spec gets (its usual rise filled in), or nothing with why when the spec cannot be made
// (a lancet lower than an equilateral arch, a segmental arch over half the span ...).
std::optional<double> archRise(const ArchSpec& s, std::string* why = nullptr);
// The step text (core/Tracery.h's text form) and the graph. Products: the arcs from A over the crown to B (west to
// east), and with a depth the extrados and `ring`, the closed arch ring (a loop).
std::optional<std::string> archText(const ArchSpec& s, std::string* why = nullptr);
std::optional<Graph> archGraph(const ArchSpec& s, const std::string& name, std::string* why = nullptr);
// The intrados arcs' products in order from A to B, and which neighbours meet tangent (true) or in a point (false).
struct ArchJoints {
    std::vector<std::string> arcs;
    std::vector<bool> tangent;  // between arcs[i] and arcs[i+1]
};
ArchJoints archJoints(const std::string& type);

struct VoluteSpec {
    int turns = 3;        // whole turns round the eye (1 to 6)
    double ratio = 0.65;  // each turn's steps (and so the gap between turns) this much of the turn before (0.2 to 0.95;
                          // card 58A: 0.65, the classical look; at 0.5 the inner turns crowd together)
    double radius = 8;    // the first quarter's radius (from its centre to the top of the volute)
    double eye = 1;       // the eye's radius (the last arc meets it tangent)
    bool left = false;    // winding anticlockwise (a left-hand volute) instead of clockwise
    Vec2 at;              // the eye's centre
};
std::optional<std::string> voluteText(const VoluteSpec& s, std::string* why = nullptr);
std::optional<Graph> voluteGraph(const VoluteSpec& s, const std::string& name, std::string* why = nullptr);

// ---- construction drawings (SVG), in the manner of a plate: the products in ink, each arc's circle carried on a little
// dashed beyond its ends, centres as crosses with their names, radius lines from the centres to the joints, the
// springing line and the axis.
struct SheetPanel {
    const Graph* graph = nullptr;
    const Evaluation* eval = nullptr;
    std::string title;     // under the panel
    std::string caption;   // a second, smaller line (span, rise, radii)
    Vec2 shift;            // where the panel's graph sits on the sheet (graph units)
};
std::string sheetSvg(const std::vector<SheetPanel>& panels, double pixelsPerUnit, const std::string& heading = {});

}  // namespace dn::tracery
