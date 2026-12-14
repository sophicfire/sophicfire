// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Picking a SubD's vertices, edges and faces on their own (docs/commands/subd_select.md): Cmd+Shift click and box, the
// highlight of the one under the cursor (light blue) and of those picked (yellow), and the loops and rings
// SelEdgeLoop, SelEdgeRing, SelFaceLoop and SelSubDEdges take.
//
// A part is picked where it is shown: a smooth SubD's vertices at their limit points, its edges along the limit curves
// under them, its faces where their patch of the surface lies; a SubD shown flat at its control net.

#include <functional>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Picking.h"

namespace dn {

// Which kinds of part a pick takes (bits).
enum : unsigned { SubDPickVertices = 1u, SubDPickEdges = 2u, SubDPickFaces = 4u, SubDPickAll = 7u };
inline unsigned subdPickBit(int kind) { return 1u << unsigned(kind); }

bool subdPartExists(const ON_SubD& s, const SubDPart& part);
// The control points (indices as subdControlPoints) of the parts: a vertex's own, an edge's two, a face's corners.
std::vector<int> subdPartPoints(const ON_SubD& s, const std::vector<SubDPart>& parts);

struct SubDPartPick {
    SubDPart part;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;  // where on it the cursor is
    explicit operator bool() const { return part.id != 0; }
};
// Where a SubD's vertices are picked and marked: where the user sees them, the control points when its control net is
// shown (PointsOn, drawn flat, the SubD panel's net on or smooth surface off), else the limit points (by vertex id).
bool subdNetShown(const Document& doc, const Object& o);
std::vector<std::pair<unsigned, ON_3dPoint>> subdVertexPoints(const Document& doc, const Object& o);

// The part under the cursor: the vertex nearest on screen within `vertexTolerance` pixels when vertices alone are wanted
// (vertex mode; with other kinds too, within `tolerance`) (as near: the nearer the viewer), else the nearest edge within
// `tolerance`, else the face there (the nearest the viewer by `distance`). With `distance` (Shaded views) a vertex or
// edge hidden behind a face is passed over for the next nearest (vertex mode: the face where the vertex shows; else the
// face under the cursor). `occlude` false (wireframe views): nothing is hidden, `distance` only picks the nearest face
// and orders vertices and edges as near on screen.
// `kinds`: SubDPick bits.
SubDPartPick pickSubDPart(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                          const ON_2dPoint& cursor, unsigned kinds, double tolerance = 7.0, double vertexTolerance = 18.0,
                          bool occlude = true);
// The parts a box takes in: vertices inside it; edges and faces wholly inside (a window) or touching it (crossing).
std::vector<SubDPart> subdPartsInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                      bool crossing, unsigned kinds);

// The same for any region on screen (Lasso, SelBrush: docs/commands/select_lasso_brush.md): `inside` says whether a
// projected point is in it, `crosses` whether a projected segment crosses its outline.
std::vector<SubDPart> subdPartsInRegion(const Document& doc, const Projector& project,
                                        const std::function<bool(const ON_2dPoint&)>& inside,
                                        const std::function<bool(const ON_2dPoint&, const ON_2dPoint&)>& crosses, bool crossing,
                                        unsigned kinds);

// How a part is drawn: lines (an edge's curve, a face's outline drawn a little inside it) and dots (a vertex).
void subdPartShape(const std::shared_ptr<const ON_Geometry>& g, const SubDPart& part, std::vector<std::vector<ON_3dPoint>>& lines,
                   std::vector<ON_3dPoint>& dots);
// The picked parts drawn yellow; one part drawn light blue (the one under the cursor).
std::vector<PreviewMarks> subdPartMarks(const Document& doc);
PreviewMarks subdHoverMarks(const Document& doc, const SubDPart& part);

// A SubD's control net as wire lines (one straight piece per edge), made once per geometry: the SubD panel's control
// net drawn from the graphics card (docs/commands/subd_panel_display.md).
std::shared_ptr<const std::vector<WireSamples>> cachedSubDNetWire(const std::shared_ptr<const ON_Geometry>& g);

// The points subdVertexPoints gives, as a point cloud made once per geometry and way of showing (vertex mode's marks,
// drawn from the graphics card).
std::shared_ptr<const ON_Geometry> cachedSubDVertexCloud(const Document& doc, const Object& o);

// The gumball's frame for one SubD face or edge picked on its own (docs/commands/subd_keys_modes.md), from its control
// net: a face's Z along its normal and X along its first edge; an edge's X along it and Z the mean of its faces'
// normals (any direction across it when it has none). Unset for anything else (no part, several, a vertex).
ON_Plane subdPartFrame(const Document& doc);
// The frame from Z (the up direction) and a direction X is turned to lie across it (another across Z when X lies
// along it). Unset when Z is zero.
ON_Plane frameFromUpAndAlong(const ON_3dVector& up, const ON_3dVector& along);

// Edge ids along the loop through an edge (straight on through four-edged points), across the ring of edges facing it
// over four-sided faces, the faces of the loop through two faces next to each other, and a SubD's edges of a type
// (0 all, 1 open, 2 creases).
std::vector<unsigned> subdEdgeLoop(const ON_SubD& s, unsigned edgeId);
std::vector<unsigned> subdEdgeRing(const ON_SubD& s, unsigned edgeId);
std::vector<unsigned> subdFaceLoop(const ON_SubD& s, unsigned face1, unsigned face2);
std::vector<unsigned> subdEdgesOfType(const ON_SubD& s, int type);

}  // namespace dn
