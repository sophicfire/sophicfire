// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Symmetry editing (docs/commands/subd_symmetry_edit.md): a state, Off or a mirror across X, Y or Z, in the World frame
// (a plane through the world origin) or Local (through the middle of the object's control points, along its own
// directions). While it is on, the SubD parts an operation works on get their partners across the plane, found by
// position: in the same SubD or in another one (two halves made apart). Unlike Reflect / Radiate (core/SubDSymmetry.h)
// nothing about the SubD changes; the pairing is made again for each operation.
//
// Where it reaches: the parts SubD edits work on (withSymmetricCopies, editParts), moving parts' points (Move, Rotate,
// Scale, the gumball, dragging: the partners move by the mirrored transform), and SubDMirrorCopy.

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/SubDEdit.h"

namespace dn {

enum class MirrorAxis { Off, X, Y, Z };

struct MirrorEditState {
    MirrorAxis axis = MirrorAxis::Off;
    bool local = false;  // Frame=Local (else World)
    bool on() const { return axis != MirrorAxis::Off; }
};
// The state (one for the program; the status bar shows it). Changed through setMirrorEdit, which tells the listener.
const MirrorEditState& mirrorEdit();
void setMirrorEdit(const MirrorEditState& s);
std::function<void()>& mirrorEditChanged();
const char* mirrorAxisName(MirrorAxis a);  // "Off", "X", "Y", "Z"

// The mirror across `axis` of the frame: World (through the origin), or Local (through `middle` along `frame`'s
// directions). Identity for Off.
ON_Xform mirrorXform(MirrorAxis axis, bool local, const ON_3dPoint& middle, const ON_Plane& frame);
// The mirror for an object under the current state (or `state`).
ON_Xform mirrorXformFor(const Document& doc, ObjectId id, const MirrorEditState& state);
// Whether a point lies on that mirror's plane (within `tol`), and the point put onto it.
bool onMirrorPlane(const ON_Xform& m, const ON_3dPoint& p, double tol);
ON_3dPoint ontoMirrorPlane(const ON_Xform& m, const ON_3dPoint& p);
// How far apart partners may be: by the objects' sizes.
double mirrorTolerance(const ON_BoundingBox& a, const ON_BoundingBox& b);

// Partners of picked parts: across objects (World) or in their own object (Local). `missing` counts picked parts whose
// partner was not found (parts on the plane are their own partners and are not counted).
struct MirrorFound {
    std::vector<SubDPart> partners;
    int missing = 0;
};
MirrorFound mirrorPartners(const Document& doc, const std::vector<SubDPart>& parts, const MirrorEditState& state);
// The picked parts of `kinds` by object, with their partners when symmetry editing is on (and `withMirror`).
std::map<ObjectId, std::vector<SubDPart>> editParts(const Document& doc, unsigned kinds, bool withMirror = true, int* missing = nullptr);
// The partners inside one net (the hook in withSymmetricCopies): World or Local (`middle`, `frame`: the object's).
NetParts mirrorNetParts(const SubDNet& net, NetParts parts, const MirrorEditState& state, const ON_Plane& frame = ON_Plane::World_xy);
// "; 2 parts had no partner across the mirror." or "".
std::string mirrorMissingText(int missing);

// Moving picked points: other SubD objects whose points are partners of the moving ones, and an object's geometry
// with its moving points moved by `xf` and their partners by the mirrored transform (points on the plane kept on it).
// Null when symmetry editing is off or the object takes no part.
std::vector<ObjectId> mirrorTransformTargets(const Document& doc);
std::unique_ptr<ON_Geometry> mirrorTransformed(const Document& doc, ObjectId id, const ON_Xform& xf);

// Parts kept by where they are, to find them again after an edit renumbers the SubD (Bridge does the mirror side
// second): a part's kind and its points (a vertex's one, an edge's two, a face's corners).
struct PartPlace {
    int kind = SubDPartVertex;
    std::vector<ON_3dPoint> pts;
};
std::vector<PartPlace> partPlaces(const Document& doc, const std::vector<SubDPart>& parts);
std::vector<SubDPart> partsAtPlaces(const Document& doc, const std::vector<PartPlace>& places);

// SubDMirrorCopy: a mirrored copy of the SubD (faces turned to face out again).
std::unique_ptr<ON_SubD> subdMirrored(const ON_SubD& s, const ON_Xform& mirror);

}  // namespace dn
