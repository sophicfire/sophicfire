// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 54A (docs/commands/batch54_sdf_region.md, docs/commands/batch54_plan.md): an SDF object turned into a mesh or
// polysurface that keeps every part's own geometry where nothing changed it, and converts only the bands where parts
// blend (the "exact-preserving engine").
//
// Why it works: our smooth minimum h = max(k - |a - b|, 0) / k, smin = min(a, b) - h^2 k / 4 is exactly min(a, b) where
// |a - b| >= k (h is exactly 0 there), and the same holds for the smooth max, the chamfer and the stairs (they only cut
// below min / above max inside the band). So outside the bands every point of the surface belongs to one part and is
// exactly that part's surface; only inside a band is the shape new. SdfField::tagged says, for any point, whose it is.
//
// How:
//   1. Exact pieces. Every part that can be kept (a primitive: sphere, box, cylinder, cone, capsule, torus, extrusion,
//      revolve, plane; a sampled part with its source object) gives its own surface: a primitive built as a NURBS solid
//      and meshed (closedMesh, every point on the true surface, each crease sharp), a source object's own mesh (its
//      triangles as they are). Repeat, RadialRepeat and Mirror give exact copies. Triangles are refined where the owner
//      changes inside them (new points on the true surface, through the face's parameters), then clipped: the part of
//      each triangle owned by its part is kept; where the owner changes along an edge the cut point is found by bisection
//      along the surface (to 1e-14 of the edge), so it lies on the band's border |a - b| = k (or on the sharp seam).
//   2. Patches. Only inside small boxes round the bands (the cut points that border a band, and the parts that are not
//      kept), the field is dual contoured on a fine grid, its points put on the surface, and the triangles clipped the
//      same way to where no exact piece owns the surface. A sampled part's distance there is its exact distance to its
//      source (triangle tree, winding number), not the grid's.
//   3. Stitching. Every cut point lies on the one border curve, from both sides; each side's border points are put into
//      the other side's border edges (the triangle there split), so the pieces and patches share points and the mesh has
//      no naked edges.
//
// No Qt; answers in English (for the AI client).

#include <memory>
#include <string>
#include <vector>

#include "core/Sdf.h"

namespace dn {

struct SdfExactSettings {
    int resolution = 0;        // the patches' grid: cells along the object's longest side (0: the tree's resolution)
    double tolerance = 0.001;  // the model's (how closely the exact pieces' meshes follow their surfaces, at least this)
    int threads = 0;           // 0: as many as the machine has
    // Card 54B: a region weight (SdfField::setRegion): leaf 0 is the base, the rest change it only where this is above 0.
    std::function<double(const ON_3dPoint&)> region;
    // Card 54-FIX: the kept flat faces that meet a band meshed again with even triangles (small at the seam, growing away
    // from it) on the same outline; off: the clipped and stitched triangles as they come (long fans).
    bool evenFlat = true;
};

// What each part became.
struct SdfExactPart {
    std::string name;    // the part's name
    std::string path;    // its place in the tree ("2/0")
    std::string shape;   // "Sphere", "Box" ... ("Field" for a sampled part)
    bool exact = false;  // kept as it is (else converted, `why`)
    std::string why;
    int copies = 1;
    int triangles = 0;   // of the result, from this part
    double area = 0;     // of the result, from this part
};

struct SdfExactResult {
    ON_Mesh mesh;                  // the tree's space, closed when the tree's surface is; normals set
    std::vector<int> faceSource;   // per face of `mesh`: the part (index into `parts`) it comes from, -1 a patch
    std::vector<SdfExactPart> parts;
    int patches = 0;               // connected patches
    double patchArea = 0, area = 0;
    int nakedEdges = 0;            // left after stitching (0 for a closed tree)
    double seamGap = 0;            // the largest distance of a stitched point from the edge it was put into (chord sag)
    double patchDeviation = 0;     // largest |field| / |gradient| at the patches' points
    double borderError = 0;        // largest | |d_a - d_b| - k | at a band's border points (round blends)
    double seconds = 0, piecesSeconds = 0, patchSeconds = 0, stitchSeconds = 0;
    int zeroAreaDropped = 0;  // card 58H: triangles of no area taken out (needles snapped, caps folded into a neighbour)
    int evenFaces = 0, evenBefore = 0, evenAfter = 0;  // card 54-FIX: flat faces meshed again, their triangles before / after
    double evenSeconds = 0;
    bool textured = false;         // card 54C: texture coordinates kept from a sampled part's mesh (patches get 0,0)
    double h = 0;                  // the patches' grid step
    std::string why;               // set when nothing could be made
    bool ok() const { return mesh.FaceCount() > 0; }
    // "2 exact pieces (Box 1: Box, Sphere 1: Sphere), 1 patch (6.1 % of the area), naked edges 0, seam gap 0.004,
    //  patch deviation 0.001, 0.12 s"
    std::string text() const;
};

// The tree's surface as a mesh that keeps the parts' own geometry outside the blends (see above). Falls back to nothing
// (why set) when the tree has no surface.
SdfExactResult sdfExactMesh(const SdfTree& t, const SdfExactSettings& s = {});

// Card 54A, NURBS output. Where every seam is sharp (Blend 0, nothing pushed or embossed) and every part is a primitive
// kept exactly, the result is the parts' own NURBS solids combined by Boolean in the tree's order: planes stay planes, a
// sphere the same sphere. Null brep (and why) otherwise; then the caller gives the exact mesh (card decision 2: a mesh,
// said so, unless NURBS is forced).
//
// Card SDF-CONV (docs/commands/sdf.md): round blends and sampled parts too. A sampled part (SDFFromObjects) whose original
// object is a closed polysurface (an extrusion, a SubD made NURBS) gives that object, in the tree's place. The parts are
// combined by the sharp Boolean, then every seam between two parts that blend is rounded: the exact faces cut back where
// the blend's band starts (|a - b| = Blend, so 1 / sin of the gap's angle times Blend from the seam) and the band filled
// with a rolling-ball fillet whose radius is fitted to that, point by point along the seam (OCCT's variable fillet; one
// radius when that fails or OCCT is not there), tangent (G1) to the faces it meets. Every face is then said to be exact
// (it lies on a part's own surface) or fitted (the bands), with the largest distance of the fitted ones from the SDF.
struct SdfExactBrepResult {
    std::unique_ptr<ON_Brep> brep;  // the tree's space, closed
    std::string why;
    int solids = 0;  // the parts' solids that went in (copies counted)
    // Card SDF-CONV: what came of the blends.
    int seams = 0;                    // seam edges rounded
    int exactFaces = 0, fittedFaces = 0;
    double exactArea = 0, fittedArea = 0;
    double deviation = 0, meanDeviation = 0;  // the fitted faces' distance from the SDF (largest, mean)
    double exactDeviation = 0;        // the exact faces' (a check: about the meshing tolerance)
    double radiusMin = 0, radiusMax = 0;
    bool variable = false;            // the fillets' radius follows the seam (else one radius)
    std::string kernel;               // which rounded them ("OCCT", "DNURBS")
    double seconds = 0;
    // "7 faces exact (82.1 % of the area), 3 fitted (the blend bands: fillets of radius 15.0-17.3, G1), deviation from
    //  the SDF max 0.71, mean 0.24; 0.4 s"
    std::string text() const;
};
SdfExactBrepResult sdfExactBrep(const SdfTree& t, double tol);

// Each visible part: kept exactly or converted, and why (for get_object; no meshing).
std::vector<SdfExactPart> sdfExactParts(const SdfTree& t);

}  // namespace dn
