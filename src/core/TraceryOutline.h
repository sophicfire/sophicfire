// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47G (docs/commands/tracery.md section 16.10): a tracery sweep along every opening's outline, the way stone
// tracery is carved. The flat bar region (outer edges and openings, exact arcs and lines: 47C's trimBars, 47D's cut
// results) is the plan; a section (a profile in (d, z): d in from the bar's edge, z up) runs round every loop like a
// picture-frame moulding cut on the edge of each eye:
//   - every loop edge carries the section as one exact surface (an arc: the section revolved round the arc's centre;
//     a line: the section extruded along it), one face per piece of the section;
//   - consecutive edges meeting at an angle are mitred: the corner of the section at depth d is where the two edges'
//     offsets at d meet (the bisector plane for two lines, the curve of equal distance for arcs); where edges run on
//     tangentially there is no mitre, the faces simply meet along the section;
//   - the top is the region with every loop moved in by the section's width (a flat face of exact arcs and lines), the
//     bottom the region itself;
// all of it built as one closed polysurface with shared edges: no Booleans, nothing between tangent pieces to fuse.
// The mitre edges are fitted curves (on exact surfaces); everything else is exact.
//
// Where the section would meet itself across a bar (a bar narrower than twice the section's width), the caller narrows
// the width and tries again (`narrow` says so).
//
// The same sweep as a distance-like field (`OutlineField`), for a fine mesh when the polysurface cannot be made.

#include <memory>
#include <string>
#include <vector>

#include "core/TraceryBars.h"
#include "opennurbs.h"

namespace dn::tracery {

// A section seen from an outline: pieces end to end in (x: d, in from the bar's edge; y: z, up), from the foot
// (d = 0 at z = 0, or on the plane further in) to the top (where the top face begins). d never below 0.
struct OutlineSection {
    std::vector<ON_NurbsCurve> pieces;
    double reach() const;   // d at the top end
    double top() const;     // z at the top end
    double widest() const;  // the largest d anywhere on it
};

struct OutlineSweepResult {
    std::unique_ptr<ON_Brep> brep;  // in the loops' plane (xy), z up
    std::string why;
    bool narrow = false;  // the section met itself across a bar, or a loop edge was used up: a narrower width may do
    int faces = 0, loops = 0, edges = 0;
    int mitres = 0;   // corners mitred
    int smooth = 0;   // tangent joins (no mitre)
    double fitError = 0;  // the largest distance of a fitted mitre edge from either face
    // The volume from the sweep itself (the divergence theorem with the field (0, 0, z): the top's area times its
    // height, plus every moulding face's ∫ z dd times the length of its edge between the mitres at that depth), far
    // quicker than integrating the trimmed faces
    double volume = 0;
    double topArea = 0;
};

// The sweep of `section` round every loop of the bar region `loops` (outer edges, openings, islands: any orientation,
// the bar told by the even-odd rule); outer edges (loops with the bar inside) take `outerSection` when given (a straight
// wall: StepOuter=No), else `section`. Both sections must end at the same top z.
OutlineSweepResult sweepOutlines(const std::vector<BarLoop>& loops, const OutlineSection& section, const OutlineSection* outerSection,
                                 double tol);

// The same solid as a field (negative inside): the section's 2D distance at (the distance in from the bar's edge, z).
// Built once; sampled millions of times (pieces near a point found through buckets).
class OutlineField {
public:
    // `deepest`: how far a point of the bar can lie from its edges (the widest bar will do)
    OutlineField(const std::vector<BarLoop>& loops, const OutlineSection& section, const OutlineSection* outerSection, double deepest);
    ~OutlineField();
    OutlineField(const OutlineField&) = delete;
    OutlineField& operator=(const OutlineField&) = delete;
    double operator()(double x, double y, double z) const;
    double top() const;
    bool ok() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace dn::tracery
