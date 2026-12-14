// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34C (docs/commands/ai_freeform.md): SubD shaping for AI clients, each on a SubD's control net (core/SubDNet.h)
// and measured on its smooth (limit) surface, so the answer gives the numbers the result really has:
//   true offset     OffsetSubD's offset made on the limit surface: the control points moved until the offset surface's
//                   limit points lie the distance out along the old surface's normals (moving the control points alone
//                   by 300 gave walls of about 230: the smooth surface lies inside its net and moves less).
//   thicken faces   a group of faces extruded as one region by a thickness, its new surface fitted the thickness off the
//                   old one (the intent op thicken with a group).
//   smooth faces    creases on a group's edges taken off and its inner points relaxed.
//   crease          edges made creases (hard) or smooth, optionally bevelled to a width first (a soft hard edge).
//   blocks          a cage from boxes and cylinders (axis-aligned), the outside of their union as four-sided faces.
//   grow            a region of faces extruded along a path in steps, turning with it (and scaling / twisting).
//   bridge          two regions of faces taken out and the openings joined by a tube of faces.
// No Qt; nothing here touches a document.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/SubDNet.h"

namespace dn {

// Each control point's limit point and the limit surface's normal there (faces' normals averaged at creases), in the
// order of the net's points (a SubD made from a net, or its vertices by id).
struct LimitPoints {
    std::vector<ON_3dPoint> p;
    std::vector<ON_3dVector> n;
};
LimitPoints limitPoints(const ON_SubD& s);

// The net's points moved (those with free[i] set) until the SubD made from it has its limit points at `target` (within
// `tol`, at most `rounds` rounds). Gives the largest miss left.
double fitLimitPoints(SubDNet& net, const std::vector<ON_3dPoint>& target, const std::vector<char>& free, int rounds, double tol);

// What an offset or thickening measured: the distance between the old and the new limit surface at the control points
// (along the old normals), and how the new points were fitted.
struct OffsetMeasure {
    double min = 0, max = 0, mean = 0;
    int samples = 0;
    double fitMiss = 0;  // the largest distance left between a fitted limit point and its target
    int refined = 0;     // card 39C2: OffsetSubD subdivided the SubD this many times first (for an even layer)
    std::string text() const;  // "297-303, mean 300"
};

// OffsetSubD on the limit surface: a copy of the SubD with its limit surface `distance` out along its normals (less than
// 0: inward); with `solid` the copy turned inside out and joined to the original at their open edges (a closed SubD
// gives a hollow shell). Null with `why`.
// Card 39C2: the whole smooth surface is fitted (not only the limit points); with `mayRefine`, a small cage still over 1 %
// uneven is subdivided once first (the same smooth surface, four times the faces: intent thicken does; OffsetSubD keeps
// the cage).
std::unique_ptr<ON_SubD> subdOffsetTrue(const ON_SubD& s, double distance, bool solid, OffsetMeasure* measured, std::string* why = nullptr,
                                        bool mayRefine = false);
// Card CMDFIX2 (11): OffsetSubD Fast=Yes. The control net only: each control point moved `distance` along the way
// subdOffsetTrue starts it (the limit normal; the faces' mitre at a crease or a corner), no fitting. The smooth surface
// then lies a little less than the distance off where it bends (about a quarter less on a coarse round cage); the walls
// of a panel that is nearly flat are as thick as asked. Measured as subdOffsetTrue measures when `measured` is given.
std::unique_ptr<ON_SubD> subdOffsetNetOnly(const ON_SubD& s, double distance, bool solid, OffsetMeasure* measured, std::string* why = nullptr);

// The faces (net indices) extruded as regions by `thickness` along the surface's normals, the new surface fitted to lie
// that far from the old one; the new top's rim is creased (so the top lies evenly off the old surface up to its edge:
// a 2 x 2 region thickened 200 measures 200 to 201). Gives the side faces; `measured` gets the distances over the region.
std::vector<int> thickenFaces(SubDNet& net, const ON_SubD& old, const std::vector<int>& faces, double thickness, OffsetMeasure* measured,
                              std::string* why = nullptr);
// Card 36B: thickenFaces, and when the layer comes out uneven (outside `evenWithin` of the thickness, a fraction) the
// whole SubD subdivided first (once, then twice: the same limit surface, four times the faces each time) and done
// again on the finer net, keeping the evenest. A coarse cage's roof thickened 400 measured 315 to 486 on its 16 points.
// `net` becomes the net used (finer when `refined` > 0); `faces` the region in it.
struct EvenThicken {
    std::vector<int> sides;
    int refined = 0;        // subdivisions done first
    int facesBefore = 0, facesAfter = 0;  // the SubD's faces before and after subdividing
    std::vector<int> region;  // the region's faces in the net used
    std::vector<std::vector<int>> children;  // when refined: each original face's faces in the net used (for its name)
};
EvenThicken thickenFacesEven(SubDNet& net, const ON_SubD& old, const std::vector<int>& faces, double thickness, OffsetMeasure* measured,
                             std::string* why = nullptr, double evenWithin = 0.1);

// The faces' creases taken off and their inner points relaxed `rounds` times. Gives how far the farthest point moved.
double smoothFaces(SubDNet& net, const std::vector<int>& faces, int rounds, std::string* why = nullptr);

// Edges creased (on) or made smooth; with bevel > 0 each edge first bevelled to that width (a narrow face along it) and
// the bevel's two sides creased instead. Gives how many edges changed.
int creaseEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edges, bool on, double bevel, std::string* why = nullptr);

// ---- a cage from blocks
struct Block {
    bool cylinder = false;
    ON_BoundingBox box;  // a box; a cylinder's bounding box
    int axis = 2;        // a cylinder's axis (0 x, 1 y, 2 z)
    double radius = 0;
    ON_3dPoint centre;   // a point on a cylinder's axis
};
// The outside of the union of the blocks as a net of four-sided faces (each block's sides cut into at least
// `segments` pieces; cylinders round in section). Empty with `why` when the blocks do not make one closed piece.
SubDNet blocksNet(const std::vector<Block>& blocks, int segments, std::string* why = nullptr);
// Card 37E: a point's distance outside the blocks' union (less than 0: inside, by how far to its boundary) and the
// nearest point of that boundary.
double blocksDistance(const std::vector<Block>& blocks, const ON_3dPoint& p, ON_3dPoint* nearest = nullptr);
// Card 37E: the net's points moved so its smooth surface stays inside the blocks (a concave corner's surface bulged out
// past them: B-spline averaging of the corner's neighbours), and with `fill` first stretched to span their box (the
// smooth surface of one box was about 84 % of it each way). Fitted at the limit points and checked on the drawn
// surface, a few rounds. `outsideBefore` / `outsideAfter`: the farthest the drawn surface lay outside the blocks.
struct BlocksFit {
    double outsideBefore = 0, outsideAfter = 0;
    int rounds = 0;
    ON_3dVector scale = ON_3dVector(1, 1, 1);  // fill: how much it was stretched each way
};
BlocksFit fitNetToBlocks(SubDNet& net, const std::vector<Block>& blocks, bool fill, std::string* why = nullptr);

// ---- grow and bridge
// The faces extruded along the path (its points, the first at the region's middle or moved there) in `steps` steps,
// each step's end turned to follow the path, scaled from 1 to `endScale` and twisted by `twist` degrees in all. Gives
// the new faces made; `endCentre` gets where the region ended.
std::vector<int> growFaces(SubDNet& net, const std::vector<int>& faces, std::vector<ON_3dPoint> path, int steps, double endScale, double twist,
                           ON_3dPoint* endCentre = nullptr, std::string* why = nullptr);
// The two regions' faces taken out and their openings joined by `segments` rows of faces. Gives the new faces (net
// indices after the regions' points inside are dropped).
std::vector<int> bridgeRegions(SubDNet& net, const std::vector<int>& a, const std::vector<int>& b, int segments, std::string* why = nullptr);

// The middle (mean of their points) and mean normal of some faces.
ON_3dPoint facesCentre(const SubDNet& net, const std::vector<int>& faces);
ON_3dVector facesNormal(const SubDNet& net, const std::vector<int>& faces);

}  // namespace dn
