// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 19, curve_guides_uv card (docs/commands/curve_guides_uv.md): guides (AddGuide, RemoveGuide), curves in a
// surface's (u, v) and back (CreateUVCrv, ApplyCrv), meshes laid on a surface (ApplyMesh, ApplyMeshUVN), isocurves found
// again (MoveExtractedIsocurve), curves of Bézier spans with handles (HandleCurve) and the dashes of a linetype as curves
// (ExtractLineTypeSegments).

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

#include "core/SplitIso.h"

namespace dn {

class Document;

// ---- guides

// "x,y,z,dx,dy,dz;..." and back (the file's DNURBS.Guides); unreadable entries are passed over.
std::string guidesText(const std::vector<ON_Line>& guides);
std::vector<ON_Line> readGuides(const std::string& text);
// A guide drawn: from `reach` before its point to `reach` after it, along its direction (one polyline, through its point).
std::vector<std::vector<ON_3dPoint>> guidePolylines(const ON_Line& guide, double reach);
// The guides as long lines for object snaps: long enough to pass every object of the document many times over.
std::vector<std::unique_ptr<ON_Curve>> guideSnapCurves(const Document& doc);
// The guide nearest a click: by the distance from the line of sight `ray` when there is one, else from the point `p`.
// -1 when there are none. `distance` and `at` (the guide's point nearest) are set when given.
int nearestGuide(const std::vector<ON_Line>& guides, const std::optional<ON_Line>& ray, const ON_3dPoint& p,
                 double* distance = nullptr, ON_3dPoint* at = nullptr);

// ---- CreateUVCrv, ApplyCrv

// A face's curves in (u, v) on the world XY plane (x = u + shift, y = v): the outline of its surface's parameter
// rectangle, then each trimming loop as one closed curve (a loop running round that rectangle itself is left out).
std::vector<std::unique_ptr<ON_Curve>> uvCurves(const ON_BrepFace& face, double shift = 0);

struct Applied {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    bool clipped = false;  // some of the curve lay outside the surface's parameters and was left out
    std::string why;       // when there are none
};
// ApplyCrv: the curve's x and y taken as the surface's u and v, fitted on the surface within `tol`. Stretches outside the
// parameter rectangle are left out; smooth stretches are fitted one by one and joined (corners stay corners).
Applied applyCurve(const ON_Curve& c, const ON_Surface& s, double tol);

// ---- ApplyMesh, ApplyMeshUVN

// ApplyMesh: each vertex's x and y as (u, v) of the surface, the vertex put there (z is not used). Faces with a vertex
// outside the parameter rectangle are left out (`dropped` says how many). Null when no face is left.
std::unique_ptr<ON_Mesh> applyMesh(const ON_Mesh& m, const ON_Surface& s, int* dropped = nullptr);
// ApplyMeshUVN: the mesh's box in world XY laid over the whole surface (x to u, y to v, by shares of their ranges, as
// FlowAlongSrf maps), z as the height along the surface's normal (against it when `flipped`: a face's m_bRev); without
// `height` every vertex on the surface. Null, with `why`, when the mesh has no width or depth in XY.
std::unique_ptr<ON_Mesh> applyMeshUVN(const ON_Mesh& m, const ON_Surface& s, bool height, bool flipped, std::string* why = nullptr);

// ---- MoveExtractedIsocurve

struct IsoSource {
    std::uint64_t object = 0;
    int face = -1;
    IsoLine line;
};
// The surface (of the document's shown surfaces and polysurfaces) the curve is an isocurve of: all its sample points
// within `tol` of one face, on one constant u or v.
std::optional<IsoSource> findIsoSource(const Document& doc, const ON_Curve& c, double tol);
// The isocurve of the face in direction `dir` (0: u fixed, 1: v fixed) through the place nearest `near`, the piece
// (inside the trims) nearest it. `value`: the fixed parameter used. Null when there is none.
std::unique_ptr<ON_Curve> isoCurveThrough(const ON_BrepFace& face, int dir, const ON_3dPoint& near, double* value = nullptr);

// ---- HandleCurve

// An anchor and the tip of its handle (the way the curve leaves it; it comes in from the mirrored side). No handle: a
// sharp corner, its handles pointing a third of the way at the neighbouring anchors.
struct HandleAnchor {
    ON_3dPoint anchor;
    std::optional<ON_3dPoint> handle;
};
// A cubic of Bézier spans (each anchor a knot of multiplicity 3, the knots spaced by the anchors' distances) through
// the anchors (at least two; three when closed). Null when there are too few.
std::unique_ptr<ON_NurbsCurve> handleCurve(const std::vector<HandleAnchor>& anchors, bool closed);
// The same curve as a cubic of Bézier spans, exactly (degree raised, knots filled to multiplicity 3, a periodic one
// clamped). Null, with `why`, for rational curves and curves of degree above 3.
std::unique_ptr<ON_NurbsCurve> bezierSpans(const ON_Curve& c, std::string* why = nullptr);
// Whether a curve already is one (non-rational cubic, every inner knot of multiplicity 3, clamped).
bool isBezierSpans(const ON_NurbsCurve& c);
// Its anchors (control points 0, 3, 6 ...; a closed curve's last one, the first again, left out).
std::vector<ON_3dPoint> anchorsOf(const ON_NurbsCurve& c);
// Anchor `k` given a handle with its tip at `tip`: the outgoing handle goes there, the incoming one turns to stay in
// line with it, keeping its own length (or taking the same one when `symmetric`). False for an anchor out of range or a
// tip on the anchor.
bool setHandle(ON_NurbsCurve& c, int k, const ON_3dPoint& tip, bool symmetric);
// The handles drawn: for each anchor, the line from its incoming handle through it to its outgoing one.
std::vector<std::vector<ON_3dPoint>> handleLines(const ON_NurbsCurve& c);

// ---- ExtractLineTypeSegments

struct Dashes {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    std::vector<ON_3dPoint> dots;  // dashes of no length
};
// The dashes of `lt` along the curve from its start, the pattern's lengths times `scale` (model units). Nothing for a
// continuous linetype; at most `limit` pieces.
Dashes linetypeDashes(const ON_Curve& c, const ON_Linetype& lt, double scale, size_t limit = 100000);

}  // namespace dn
