// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Direct editing of solids (batch 25, docs/commands/direct_pick_drag.md): faces picked on their own (Document::faceParts)
// pushed, pulled, moved and turned with the gumball, no command first; a push into another solid joins it or carves it.
// The geometry and the document's side live here; the window's side is src/MainWindowDirectEdit.cpp.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/MoveFace.h"
#include "opennurbs.h"

namespace dn {

// A point on face `face` at the middle of its trimmed area (the average of its outer loop, pulled onto the face).
ON_3dPoint faceMiddle(const ON_Brep& b, int face);

// The gumball's frame for the picked faces: origin at the middle of the picked faces, z along the first face's outward
// normal, x along the longest edge of a flat face (else any direction across the normal). Unset when no face is picked.
ON_Plane facePartsFrame(const Document& doc);

// What a drag does to the faces.
struct FaceDrag {
    enum class Kind { Push, Move, Rotate } kind = Kind::Push;
    double distance = 0;                             // Push: along each face's own outward normal (negative: in)
    ON_3dVector move = ON_3dVector::ZeroVector;      // Move
    ON_Xform rotation = ON_Xform::IdentityTransformation;  // Rotate (about a line in the face)
};

struct FaceDragResult {
    std::unique_ptr<ON_Brep> brep;  // null when refused
    std::string why;
    std::string how;         // "planar" (DNURBS), "stretch" (OCCT), "offset" (OCCT)
    std::vector<int> faces;  // the dragged faces in `brep`, where they could be found again (-1 where not)
};
// `faces` of the closed solid `b` dragged. Solids bounded by planes: DNURBS's own planar way (movePlanes / moveFaces).
// Others: a push of flat faces is first tried as a stretch (cut across below the faces, the part above moved, the gap
// filled straight), then as OCCT's face offsetting; sideways moves and turns are refused.
FaceDragResult dragFaces(const ON_Brep& b, const std::vector<int>& faces, const FaceDrag& d, double tol);

// The stretch's cut (in the plane, normal along the faces' outward normal): just below the faces and the faces tangent
// to them, where the solid has straight walls only and nothing else lies above but what is connected to the faces.
// nullopt (with the reason) when the faces are not all flat and facing one way, or the solid does not allow it.
// `depth`, when given, gets how far in the faces can be pushed while the sides stay straight.
std::optional<ON_Plane> stretchCut(const ON_Brep& b, const std::vector<int>& faces, double tol, std::string& why,
                                   double* depth = nullptr);
// The stretch itself: `b` cut by the plane, the part above moved `distance` along its normal and joined again with the
// gap filled (or the slab taken away). Installed by a program built with OCCT (src/occt/OcctStretch.cpp).
using FaceStretching = std::function<MoveFacesResult(const ON_Brep& b, const ON_Plane& cut, double distance, double tol)>;
void setFaceStretching(FaceStretching f);
bool faceStretchingAvailable();

// Boolean of two closed solids for a push into another solid; installed with OCCT, else DNURBS's own (Boolean.h).
enum class DirectBooleanOp { Union, Difference, Intersection };
using SolidBooleaning = std::function<std::vector<std::unique_ptr<ON_Brep>>(const ON_Brep& a, const ON_Brep& b, DirectBooleanOp op,
                                                                            double tol, std::string& why)>;
void setSolidBooleaning(SolidBooleaning f);
// Whether one is installed (a program built with OCCT); BooleanUnion falls back on it (Boolean.cpp, batch 32A).
bool solidBooleaningInstalled();
std::vector<std::unique_ptr<ON_Brep>> directBoolean(const ON_Brep& a, const ON_Brep& b, DirectBooleanOp op, double tol,
                                                    std::string& why);
// Card 47E: many closed solids fused at once (OCCT's general fuse, faces in one surface merged after), for unions of many
// parts touching along faces and meeting tangentially (swept tracery bars). Installed with OCCT; without it, nothing
// (fuseSolidsInstalled false: use booleanSets).
using SolidsFusing = std::function<std::vector<std::unique_ptr<ON_Brep>>(const std::vector<const ON_Brep*>& solids, double tol,
                                                                         std::string& why)>;
void setSolidsFusing(SolidsFusing f);
bool solidsFusingInstalled();
std::vector<std::unique_ptr<ON_Brep>> fuseSolids(const std::vector<const ON_Brep*>& solids, double tol, std::string& why);
// DrawCut follow-up 2 (docs/commands/model_tools.md, "Many copies"): one solid and many tools in one Boolean (OCCT's
// general fuse: the tools all at once, not one after another), Difference or Union. Installed with OCCT; without it,
// nothing (solidsCuttingInstalled false: use booleanSets).
using SolidsCutting = std::function<std::vector<std::unique_ptr<ON_Brep>>(const ON_Brep& body, const std::vector<const ON_Brep*>& tools,
                                                                          DirectBooleanOp op, double tol, std::string& why)>;
void setSolidsCutting(SolidsCutting f);
bool solidsCuttingInstalled();
std::vector<std::unique_ptr<ON_Brep>> cutSolidsAtOnce(const ON_Brep& body, const std::vector<const ON_Brep*>& tools, DirectBooleanOp op,
                                                      double tol, std::string& why);

// Boolean=Auto|None: whether a push into another solid joins it (out) or carves it (in). Remembered by the program.
enum class PushBoolean { Auto, None };
PushBoolean pushBoolean();
void setPushBoolean(PushBoolean b);

// The picked faces (Document::faceParts) dragged, as one undo step: each object's faces together; with Boolean=Auto a
// push out that now reaches another solid is joined with it, a push in carves the slab it swept out of the solids it
// reaches. The dragged faces are picked again on the result where found.
struct FaceDragApplied {
    size_t changed = 0;   // objects changed
    size_t joined = 0;    // other solids joined
    size_t carved = 0;    // other solids carved
    std::string why;      // set when nothing was done
    std::string how;
};
FaceDragApplied applyFaceDrag(Document& doc, const FaceDrag& d);

// What the drag would make: the result's edges highlighted, the objects quiet; `why` / readout when it cannot be done.
// The last result is kept (the same drag asked again is not worked out again).
Preview faceDragPreview(const Document& doc, const FaceDrag& d);

// A line of the solid as the stretch across `cut` by `d` takes it (for the drag's preview).
PreviewPolyline stretchedLine(const PreviewPolyline& line, const ON_Plane& cut, double d);

// Picked edges (Document::edgeParts) moved with the gumball (the user, 2026-12-03: "移动线出不来操作轴"): the edges'
// ends move, the faces round them follow as MoveEdge makes them (MoveEdge.h: flat solids with straight edges).
// The frame: origin at the middle of the last picked edge, x along it, z out of the solid between its two faces.
ON_Plane edgePartsFrame(const Document& doc);
struct EdgeDragApplied {
    size_t changed = 0;  // objects changed
    std::string why;     // set when nothing was done
};
// As one undo step; the moved edges are picked again on the result.
EdgeDragApplied applyEdgeDrag(Document& doc, const ON_3dVector& move);
// The result's edges, highlighted; its readout says why when it cannot be done.
Preview edgeDragPreview(const Document& doc, const ON_3dVector& move);

// The picked faces' outlines (blue), and the face or edge under the cursor (light blue) for hovering.
std::vector<PreviewMarks> facePartMarks(const Document& doc);
PreviewMarks faceHoverMarks(const ON_Brep& b, int face);
PreviewMarks edgeHoverMarks(const ON_Brep& b, int edge);

}  // namespace dn
