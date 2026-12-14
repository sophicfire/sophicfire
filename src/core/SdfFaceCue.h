// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-PP (docs/commands/sdf.md, "SDF Push/Pull 的反馈"): what the SDF commands show under the cursor: the SDF object's
// surface under the mouse ray. Card SDF-CUE (docs/commands/sdf.md, "SDF-CUE 完成"): the face or part under the cursor drawn
// as a clean schematic frame worked out from the primitive itself (a box face's rectangle, a cap's circle, a round side's
// end circles and silhouette, a part's wireframe), not traced off the mesh: no zigzag, nothing to label, the same frame
// moved with a drag. Where the object hides a stretch of the frame it is drawn dashed and fainter, so the frame reads whole.
#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Sdf.h"

namespace dn {

// An SDF object's surface where a ray first meets it.
struct SdfSurfaceHit {
    ObjectId id = 0;
    SdfObject obj;
    SdfHit hit;                                    // the tree's space
    ON_3dPoint at;                                 // the point, in the model
    ON_3dVector normal = ON_3dVector::ZAxis;       // the face's way out in the model (unit); the surface's own where
                                                   // there is no face to move (hit.face < 0)
    double t = 0;                                  // how far along the ray
};

// The nearest visible, selectable SDF object's surface along `ray` (only object `only` when given).
std::optional<SdfSurfaceHit> sdfSurfaceUnder(const Document& doc, const ON_Line& ray, ObjectId only = 0);

// ---- card SDF-CUE: frames from the primitives

// A frame in the tree's space: its lines (open or closed polylines) and the face's area (loops filled even-odd; empty
// when it has none).
struct SdfFrame {
    std::vector<PreviewPolyline> lines;
    std::vector<PreviewPolyline> fill;
    bool empty() const { return lines.empty(); }
};

// Face `face` of part `part` (as sdfRayHit gives it), in the tree's space: a box face's rectangle (its corners rounded
// as the part's are), a cylinder's or cone's cap circle, a round side's end circles and its two silhouette lines across
// `toViewer` (the tree's space, towards the viewer), a sphere's silhouette circle, a torus' four circles, an
// extrusion's outline at that end. A plane (face -1): a square round `near`. `near` (the tree's space) also picks which
// copy of a repeated part. Empty when the part has no such face.
SdfFrame sdfFaceFrame(const SdfTree& t, const SdfPath& part, int face, const ON_3dVector& toViewer,
                      const ON_3dPoint& near = ON_3dPoint::UnsetPoint);
// A part's wireframe in the tree's space (every copy of a repeated part, up to 64): a box's edges, a cylinder's or cone's
// end circles and silhouette lines, a sphere's silhouette and equator, a capsule's outline and rims, a torus' four
// circles, an extrusion's outlines and its corners' uprights, a revolve's profile four times round, a sampled part's box,
// a plane's square round `near`; a group: the box round its parts. No fill.
SdfFrame sdfPartFrame(const SdfTree& t, const SdfPath& part, const ON_3dVector& toViewer,
                      const ON_3dPoint& near = ON_3dPoint::UnsetPoint);

// A frame as shown: in the model, the stretches the object hides from a viewer looking along -toViewer split off (drawn
// dashed and fainter), and the face's area.
struct SdfCue {
    std::vector<PreviewPolyline> seen, hidden;
    std::vector<PreviewPolyline> fill;
    bool empty() const { return seen.empty() && hidden.empty(); }
};
// `frame` put in the model by o.toWorld, cut into short even steps and split where o hides it (`toViewer` in the model).
SdfCue sdfCueOf(const SdfObject& o, const SdfFrame& frame, const ON_3dVector& toViewer);
// The cue moved by `x` (a drag's ghost when only a translation).
SdfCue movedCue(const SdfCue& cue, const ON_Xform& x);

// The last few cues, remembered per object (its geometry: a drag swaps it), part, face and view (within 2 degrees), so
// a hover that stays on one face works nothing out again.
class SdfCueCache {
public:
    // The face's cue (`at`: the point under the cursor in the model; `toViewer` in the model).
    SdfCue face(const Document& doc, ObjectId id, const SdfObject& o, const SdfPath& part, int face, const ON_3dPoint& at,
                       const ON_3dVector& toViewer) const;
    // The part's wireframe as a cue.
    SdfCue part(const Document& doc, ObjectId id, const SdfObject& o, const SdfPath& part, const ON_3dPoint& at,
                       const ON_3dVector& toViewer) const;
    int built() const { return m_built; }  // cues worked out so far (tests: a hover on one face does it once)

private:
    struct Entry {
        ObjectId id = 0;
        // The object's geometry it was worked out for (weak: a freed mesh's address can be taken by the next one).
        std::weak_ptr<const ON_Geometry> geometry;
        SdfPath part;
        int face = -2;  // -2: the part's wireframe
        ON_3dVector toViewer = ON_3dVector::ZeroVector;
        ON_3dPoint near = ON_3dPoint::UnsetPoint;  // where it matters (a plane's square, a repeated part's copy)
        bool nearMatters = false;
        double nearTol = 0;
        SdfCue cue;
    };
    mutable std::vector<Entry> m_entries;  // most recent last
    mutable int m_built = 0;
    const SdfCue& get(const Document& doc, ObjectId id, const SdfObject& o, const SdfPath& part, int face, const ON_3dPoint& at,
                      const ON_3dVector& toViewer) const;
};

// How a cue is drawn: under the cursor (or a drag's ghost): a thin even blue line, the hidden stretches dashed and
// fainter, the face lightly tinted; the chosen part (SDFEdit) when not under the cursor: thinner and quieter.
enum class SdfCueLook { Hover, Chosen };
void addSdfCue(Preview& pv, const SdfCue& cue, SdfCueLook look = SdfCueLook::Hover);

}  // namespace dn
