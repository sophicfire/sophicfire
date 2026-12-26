// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// QuadRemesh (docs/commands/remesh_ngons.md): a mesh laid out again as tidy quads (a few triangles where the quads
// cannot run on), to edit as a SubD.
//
// How (our own code, after the published "field-aligned" remeshing idea): the input is made a fine, even triangle mesh
// (decimated when much finer than needed, long edges halved when coarser); every point gets a direction out of four at
// right angles (a "cross"), smoothed over the surface and pulled along hard edges, open edges and the principal
// curvature; then every point gets the nearest corner of a square grid of the quads' size, laid along its cross and
// smoothed the same way. Neighbouring points on the same grid corner become one output point, points one grid step apart
// an output edge; the faces are the loops of those edges. The points are put back on the surface (on the hard edges for
// points from them) and evened out a little. Both smoothings run from a coarse version of the mesh down to the fine one,
// so the crosses agree over the whole surface.
//
// The user, 2026-11-17 ("quad remesh 是破面，而且排线太乱"): quads only, sound and tidy. Points at one place are joined
// first; two layouts are made and the better kept (triangles left at the quads' size paired off by walking them across
// quads, or quads twice the size cut in four); holes in a closed result are closed, stray pieces dropped, poles taken
// out by local changes, and the net evened out towards squares on the input's surface (crumpled spots untangled). A
// closed input that still comes out unsound is remeshed from a voxel copy of it.

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct QuadRemeshSettings {
    int targetQuads = 2000;
    // 0..100: how much smaller the quads get where the surface bends (0: all the same size).
    double adaptiveSize = 50;
    // Edges where faces meet at more than `hardAngle` degrees stay edges of the result (as creases in a SubD).
    bool detectHardEdges = true;
    double hardAngle = 30;
    // 0 none, 1 X (mirror across the world YZ plane), 2 Y, 3 Z: one half is remeshed and mirrored.
    // kQuadSymmetryAuto (the command's default, 2026-12-22): as X, Y or Z when the mesh is its own mirror image across a
    // world plane or the plane through its middle (quadSymmetryOf), else none.
    int symmetry = 0;
    // What the command makes of it (the remeshing itself does not look at this): a SubD, or a mesh.
    bool outputSubD = true;
    // ---- batch 18 (docs/commands/remesh_retopo.md)
    // Lines a run of edges should follow (GuideCurves, and the borders between polygroups with KeepPolygroups): edges of
    // the result, not creased.
    std::vector<std::vector<ON_3dPoint>> guides;
    // DensityPaint: the input mesh's vertex colours as painted density, red smaller quads (to half the size), blue larger
    // (to twice); white and unpainted as usual.
    bool densityPaint = false;
    // What the command adds to `guides` from the objects (the remeshing itself does not look at these): the borders
    // between their polygroups (KeepPolygroups); and, from the window, a request to paint density first.
    bool keepPolygroups = true;
    bool paintRequested = false;
    // ---- the user, 2026-11-18 ("结构线不够漂亮"): the grid integrated over the whole surface at once (a seamless
    // parametrization of the cross field, whole-number steps across its cuts), not snapped point by point; the local
    // way stays as the fallback when that fails. Off: the local way only (for comparison).
    bool globalLayout = true;
    // ---- card 39Y: parts of a closed input thinner than the quads (a generated chair's legs) get quads small enough to
    // go round them, the count going up (at most four times; ThinParts=Yes). Off (the default), the result's note only
    // says how much is that thin and about what count would keep it.
    bool thinParts = false;
    // The two point-by-point layouts, made and compared when neither whole-surface layout came out well: 1 always (as
    // ever); 2 only when one of the whole-surface layouts is at least sound (closed, quads only, no fold of its own
    // making), so that with both unsound the better of them is taken as it is (QuadRemesh sets this itself for the
    // layouts on an input folded over itself, where a voxel copy is on its way: quadremesh_speed.md, sections 8 and 9;
    // the result then says so in pointByPointLeftOut); 0 never.
    int localFallback = 1;
    // 2026-12-24: told what is being made now ("layouts on the input", "voxel copy of the input", "layouts on the
    // voxel copy"), on the calling thread, so the progress text can say more than "Remeshing" in a run of a minute.
    // May be empty.
    std::function<void(const std::string&)> phase;
};

constexpr int kQuadSymmetryAuto = 4;

// The plane a mesh is its own mirror image across, near enough for quads of the settings' size: a dense mesh with its
// points anywhere (a remesh, sculpted evenly) counts by its surface, not its points. axis -1: none. Guides must be even
// too, and painted density is never taken for even.
struct QuadSymmetry {
    int axis = -1;      // 0 x, 1 y, 2 z
    double at = 0;      // where the plane crosses the axis
    double worst = 0;   // the furthest a mirrored point lies from the surface
};
QuadSymmetry quadSymmetryOf(const ON_Mesh& m, const QuadRemeshSettings& s);

struct QuadRemeshResult {
    bool ok = false;
    std::string why;
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;    // loops of points, turning anticlockwise seen from outside
    std::set<std::pair<int, int>> creases;  // edges (smaller index first) along hard edges
    std::set<int> corners;                  // points at the hard edges' corners
    int quads = 0, triangles = 0, others = 0;
    // Said to the user when it was remeshed from a voxel copy (a closed mesh folding through itself).
    std::string note;
    // The input's sharp corners (where long hard lines meet), which `corners` should all have (the user, 2026-11-18:
    // a layout that lost some is made again).
    int sharpCorners = 0;
    // 2026-12-23 (the user: 17 万面要 431 秒，先分阶段计时): where the time went. One layout pass fills `stages` (its
    // stages in order, seconds each); the whole remeshing fills `timings`: every layout made and every other step, in
    // order, with its seconds and, for a layout, its stages. quadRemeshTimeLine() says it in one line.
    struct Timing {
        std::string what;
        double seconds = 0;
        std::vector<std::pair<std::string, double>> stages;
    };
    std::vector<std::pair<std::string, double>> stages;
    std::vector<Timing> timings;
    // 2026-12-23 (the user: 6,244 quads of fans where 20,000 were asked, 8 mm from the input, answered as a success):
    // how the result stands against what was asked and against the input, measured on whichever result goes back.
    // `poor` says in words why it should not be built on (empty: nothing against it); the command's answer begins
    // with it.
    struct Standing {
        int asked = 0;                     // the quads asked for
        double quad = 0;                   // their edge at that count
        double devMean = -1, devMax = -1;  // between the result and the input, both ways, model units (-1: not measured)
        int foldFaults = -1;               // folded edges with a face the wrong way round on the input
        int inputFolded = 0;               // the input's own folded edges (faces lying back on their neighbours)
        int inputEdges = 0;
    } standing;
    std::string poor;
    // The point-by-point layouts were left out where they would have been compared (localFallback 2).
    bool pointByPointLeftOut = false;
};
// "Time: layouts on the input 180 s (global at size 92 s: solve 76, ...; ...); voxel copy 3 s; ...": empty when nothing
// was timed.
std::string quadRemeshTimeLine(const QuadRemeshResult& r);

// `progress` (0..1) is called now and then; when it gives false the work stops (why = "Cancelled.").
QuadRemeshResult quadRemesh(const ON_Mesh& input, const QuadRemeshSettings& s,
                            const std::function<bool(double)>& progress = {});

// ---- the user, 2026-11-17 ("quad remesh 是破面，而且排线太乱"): how sound and how tidy a net of faces is.
struct QuadMeshQuality {
    int points = 0, faces = 0, quads = 0, triangles = 0, others = 0;
    int openEdges = 0;          // edges with one face
    int nonManifoldEdges = 0;   // edges with more than two faces
    int pinchedPoints = 0;      // points whose faces are not one fan (two fans meeting at a point)
    int misorientedEdges = 0;   // edges whose two faces run along them the same way
    int degenerateFaces = 0;    // a point twice, or (next to) no area
    int foldedEdges = 0;        // edges where the two faces turn back on each other (normals more than 120 degrees apart)
    int interiorPoints = 0, valence4 = 0, poles = 0;  // points not on an open edge; of them with 4 edges; with other counts
    double valence4Share = 0;   // valence4 / interiorPoints
    double meanAspect = 0, maxAspect = 0;      // quads: the longer pair of opposite sides over the shorter
    double meanAngleDev = 0, maxAngleDev = 0;  // quads: |corner angle - 90| in degrees
    // The user, 2026-11-18 ("结构线不够漂亮"): how straight the edge loops run. Through each inner point with four edges
    // a loop goes on by the opposite edge; `meanTurn` is how much it turns there on the surface (degrees, in the
    // point's tangent plane, both loops through the point counted); `meanLoopEdges` the mean number of edges of a loop
    // between two poles, open edges or itself (a ring round a cylinder counts all its edges).
    double meanTurn = 0;
    double meanLoopEdges = 0;
    bool closedManifold() const { return openEdges == 0 && nonManifoldEdges == 0 && pinchedPoints == 0 && misorientedEdges == 0 && degenerateFaces == 0; }
};
QuadMeshQuality quadMeshQuality(const std::vector<ON_3dPoint>& pts, const std::vector<std::vector<int>>& faces);
QuadMeshQuality quadMeshQuality(const ON_Mesh& m);
QuadMeshQuality quadMeshQuality(const ON_SubD& s);  // its control net
std::string describeQuality(const QuadMeshQuality& q);

// The result as a mesh (quads and triangles) or as a SubD (hard edges creased, their corners kept sharp).
ON_Mesh quadRemeshMesh(const QuadRemeshResult& r);
std::unique_ptr<ON_SubD> quadRemeshSubD(const QuadRemeshResult& r, std::string* why = nullptr);

// The mesh a command remeshes or wraps from an object: a mesh, a SubD's surface, a surface or polysurface (or an
// extrusion) meshed finely. Empty when the object has no surface.
ON_Mesh meshForRemesh(const ON_Geometry& g);

}  // namespace dn
