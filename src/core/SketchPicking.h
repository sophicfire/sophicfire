// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Picking parts of Sketch objects (docs/commands/sketch_groups_paint.md, sketch_edit_tools.md): the face or edge under
// the cursor, what single, double and triple clicks take, the edges a drag sweeps over (SketchEraser), what the Sketch
// tools act on from the selection, and how picked parts are drawn.

#include <map>
#include <memory>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Picking.h"
#include "core/SketchModel.h"

namespace dn {

// A face or edge of a Sketch object (model indices, as read from its geometry now).
struct SketchPartPick {
    ObjectId id = 0;
    int kind = 0;  // 0 an edge, 1 a face
    int index = -1;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;
    explicit operator bool() const { return id != 0 && index >= 0; }
};

// The edge (within `tolerance` pixels; shown edges only) or else the face of a Sketch object under the cursor. With
// `distance` (Shaded views), not an edge behind the face hit. Groups are passed over (they are picked whole).
SketchPartPick sketchPartAt(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                            const ON_2dPoint& cursor, double tolerance);
// What a click takes: 1 the part, 2 a face with its edges (an edge with its faces), 3 everything joined to it.
std::vector<Document::SketchPart> sketchClickParts(const SketchModel& m, const SketchPartPick& p, int clicks);
// The edges of Sketch objects a drag along `path` (screen) passes within `radius` pixels of: each as its object and the
// middle of the edge (every edge, shown or not; the command decides).
std::vector<BoxSample> sketchEdgesAlong(const Document& doc, const Projector& project, const std::vector<ON_2dPoint>& path,
                                        double radius);
// Drawing picked parts: their edges and the outlines of their faces (marks), and the faces as tinted areas.
std::vector<PreviewMarks> sketchPartMarks(const Document& doc);
std::vector<std::vector<PreviewPolyline>> sketchPartFills(const Document& doc);

// A Sketch object's faces by their own colours (docs/commands/sketch_groups_paint.md: the Sketch display mode shows
// them): one piece of geometry per colour (faces without one under ON_Color::UnsetColor); empty when no face has a colour
// or it is not a Sketch brep. Kept while the geometry lives.
std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> sketchColourPieces(const std::shared_ptr<const ON_Geometry>& g);

// What the Sketch tools act on: the parts picked on their own (faces and edges, by object) and the objects selected
// whole.
struct SketchSelection {
    std::map<ObjectId, std::pair<std::vector<int>, std::vector<int>>> parts;  // (faces, edges)
    std::vector<ObjectId> whole;
    bool empty() const { return parts.empty() && whole.empty(); }
};
SketchSelection sketchSelection(const Document& doc);
// The points of some faces and edges.
std::vector<int> partVertices(const SketchModel& m, const std::vector<int>& faces, const std::vector<int>& edges);

}  // namespace dn
