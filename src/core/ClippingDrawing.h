// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Clipping drawings (docs/commands/clipping_drawings.md): a flat 2d drawing of what a clipping plane cuts: the section
// lines (thick), the fills of the cut faces and, optionally, the lines seen behind the plane (thin, Make2D's way, hidden
// ones left out). Each drawing is a group on the layer "ClippingDrawings::<plane name>"; every member carries, in its
// user text (saved in the 3dm file), the drawing's id, its source plane's id and its options, so it can be found,
// edited and updated again after saving and opening.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "opennurbs.h"

namespace dn {

enum class DrawingPlace { Flat, InPlace };

struct ClippingDrawingOptions {
    bool projected = true;                 // the lines seen behind the plane
    double depth = 0;                      // how far behind the plane to look; 0: unlimited
    bool fill = true;                      // the cut faces filled (pattern and colour: the plane's section style)
    DrawingPlace place = DrawingPlace::Flat;
    double sectionWeight = 0.5;            // print widths, mm
    double projectedWeight = 0.18;
    // NestedClippingDrawing (docs/commands/blocks_layers_more.md): the other clipping planes that also clip the model
    // (only what is on the kept side of each is drawn), by id. Empty for a plain clipping drawing.
    std::vector<ON_UUID> nested;
    bool operator==(const ClippingDrawingOptions&) const = default;
};
std::string clippingDrawingOptionsText(const ClippingDrawingOptions& o);
ClippingDrawingOptions clippingDrawingOptionsFromText(const std::string& text);

// The user text keys a drawing's members carry.
inline constexpr const char* kDrawingKey = "DNURBS.ClippingDrawing";           // the drawing's own id
inline constexpr const char* kDrawingSourceKey = "DNURBS.ClippingDrawing.Source";  // the clipping plane's id
inline constexpr const char* kDrawingOptionsKey = "DNURBS.ClippingDrawing.Options";
inline constexpr const char* kDrawingOffsetKey = "DNURBS.ClippingDrawing.Offset";  // Flat: where the plane's origin lies
inline constexpr const char* kDrawingRoleKey = "DNURBS.ClippingDrawing.Role";      // Section, Fill or Projected

// Whether the object is a member of a clipping drawing (the viewports never clip those).
bool isClippingDrawingMember(const Object& o);

// One drawing's parts, in the plane's own coordinates (laid in the world xy plane: x along the plane's x axis, y along
// its y axis, the plane's origin at 0,0).
struct ClippingDrawingParts {
    std::vector<std::unique_ptr<ON_Curve>> section;
    struct Fill {
        std::unique_ptr<ON_Hatch> hatch;
        ON_Color color = ON_Color::UnsetColor;
        int pattern = 0;
    };
    std::vector<Fill> fills;
    std::vector<std::unique_ptr<ON_Curve>> projected;
    ON_BoundingBox box;     // round all of them
    bool stopped = false;   // `progress` said stop: nothing made
};

// The objects a clipping drawing looks at: shown ones with faces (no clipping planes, curves, or drawings' members).
std::vector<ObjectId> drawnObjects(const Document& doc);

// The drawing of the shown objects at this clipping plane, limited to the kept sides of `options.nested` (the planes
// still in `doc`). `progress` (optional): how far it has got (0..1); false stops the work.
ClippingDrawingParts makeClippingDrawingParts(const Document& doc, const ON_ClippingPlaneSurface& plane,
                                              const ClippingDrawingOptions& options,
                                              const std::function<bool(double)>& progress = {});

// The section curves (in a plane) cut back to the kept side (value <= 0) of each of `keep`: pieces on the other side
// left out; where a closed region is cut, the cut closed by a straight line along the cutting plane (closed loops come
// back closed). `plane`: the curves' plane.
std::vector<std::unique_ptr<ON_Curve>> clipSectionCurves(std::vector<std::unique_ptr<ON_Curve>> curves, const ON_Plane& plane,
                                                         const std::vector<ON_PlaneEquation>& keep, double tol);

// The transform from the plane's own coordinates to where the drawing lies: Flat: moved by `offset` in the world xy
// plane; InPlace: onto the plane.
ON_Xform drawingPlacement(const ON_Plane& plane, DrawingPlace place, const ON_2dVector& offset);

// One drawing in the document.
struct ClippingDrawingInfo {
    ON_UUID id = ON_nil_uuid;
    ON_UUID source = ON_nil_uuid;  // the clipping plane's id
    ClippingDrawingOptions options;
    ON_2dVector offset = ON_2dVector::ZeroVector;
    std::vector<ObjectId> members;
    int layer = -1;
};
// The drawing an object belongs to (members empty when none).
ClippingDrawingInfo clippingDrawingOf(const Document& doc, ObjectId member);
// Every drawing, in order of first appearance.
std::vector<ClippingDrawingInfo> clippingDrawings(const Document& doc);

// Adds the drawing (one group; the layer "ClippingDrawings::<name>", made when missing) and returns its members.
// `info.id` nil: a new id. Offset and options as `info` says.
std::vector<ObjectId> addClippingDrawing(Document& doc, ClippingDrawingParts& parts, ClippingDrawingInfo& info,
                                         const std::string& planeName);
// The name of a clipping plane for the layer: its own name, or "Clipping plane NN" by its place among the planes.
std::string clippingPlaneName(const Document& doc, ObjectId plane);

// ---- exports (ExportClippingDrawings). A drawing as flat 2d items, in its own coordinates (as made).
struct FlatDrawing {
    struct Line {
        std::vector<ON_2dPoint> points;  // a polyline (curves sampled finely), closed when it ends where it starts
        double weight = 0.25;            // mm
        ON_Color color = ON_Color::Black;
        bool isLine = false;             // a straight line (DXF LINE)
        std::string role = "Section";    // Section or Projected (the DXF layer)
    };
    struct Fill {
        std::vector<std::vector<ON_2dPoint>> loops;  // outline first, then holes
        ON_Color color = ON_Color::Black;
        std::string pattern = "Solid";
        bool solid = true;
        std::vector<std::vector<ON_2dPoint>> patternLines;  // a pattern's lines clipped to the region (not solid)
        double patternAngle = 0, patternScale = 1;
    };
    std::string name;
    std::vector<Line> lines;
    std::vector<Fill> fills;
    ON_BoundingBox box;
};
FlatDrawing flatDrawing(const Document& doc, const ClippingDrawingInfo& d, const std::string& name);
// Written to `path`: .dxf, .svg or .pdf by its extension. `scale`: model units per paper unit (SVG and PDF are in
// millimetres on paper; DXF keeps model units). Several drawings go side by side, a gap apart. False with `why`.
bool writeFlatDrawings(const std::vector<FlatDrawing>& drawings, const std::string& path, ON::LengthUnitSystem units,
                       double scale, std::string& why);

// ---- ExportClippingSectionInfo: per object cut, its section's area (outlines less holes) and perimeter.
struct SectionInfoRow {
    std::string plane, object, layer;
    double area = 0, perimeter = 0;
    bool closed = false;  // area only for closed objects (capped)
};
std::vector<SectionInfoRow> sectionInfo(const Document& doc, const std::vector<ObjectId>& planes);
std::string sectionInfoCsv(const std::vector<SectionInfoRow>& rows, ON::LengthUnitSystem units);
// The area inside closed planar curves (nested: a loop inside another is a hole), exact to the curves (Gauss
// quadrature of Green's theorem along each span).
double enclosedArea(const std::vector<const ON_Curve*>& closed, const ON_Plane& plane);

}  // namespace dn
