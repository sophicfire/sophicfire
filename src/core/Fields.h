// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62D (docs/commands/batch62_live_modeling.md, "62D 场"): fields, layered falloffs. A field gives every point of space
// a value from 0 to 1. The idea is the public one of falloff fields in C4D, 3ds Max and Maya (only the concept; names,
// behaviour and code are our own).
//
// A field is an ordinary document object: a point cloud coloured by the field's value (the gradient preview: blue 0 ..
// red 1, points under 0.02 left out) carrying the field itself as DNURBS's own user data (FieldData, saved in the 3dm
// file; Rhino opens the coloured point cloud). Moving, turning or scaling the object moves the field with it.
//
// A field object holds layers, worked out in order from 0. Each layer is one kind:
//   Sphere   1 within Radius - Falloff of Center, 0 from Radius on, straight between
//   Box      the same, measured to a box (Center, Size along its own axes): 1 inside the box shrunk by Falloff, 0 outside
//   Linear   a ramp from Start (0) to End (1), along the line between them (flat across it)
//   Radial   about an axis (Center, Axis): Mode=Angle a ramp round it from its start direction (0) over Angle degrees
//            (1); Mode=Distance by the distance from the axis, as Sphere
//   Curve    by the distance to a curve, as Sphere
//   Object   by the distance to an object (card 44C's distance measure: its triangles' closest point; inside a closed
//            one counts as 0 away), as Sphere
//   Noise    smooth noise (our own gradient noise, octaves) about 0.5; Scale is the size of its features
//   Image    a picture's brightness projected along the plane's normal (Origin, Width along its x, Height along its y);
//            0 off the picture
// Smooth=Yes (the default for the falloff kinds) eases a layer's own value (3t² - 2t³) so it has no kink at 0 and 1;
// and has a blend mode with what the layers before it made (acc, starting at 0; v: this layer's value):
//   Add min(1, acc + v), Multiply acc * v, Max, Min, Subtract max(0, acc - v), Invert acc + v - 2 acc v (acc turned over
//   where v is 1, kept where v is 0); then mixed in by Strength (0 .. 1). Before blending a layer's value can go through
//   a remap curve (points x,y, straight between them) and a clamp (ClampMin .. ClampMax). The result is always 0 .. 1.
//
// Three uses:
//   1. a mask on a modifier layer (core/Modifiers.h, Modifier::mask): the field's value scales how strongly the layer
//      works (maskedMorph and the others below; what "strength" means for each modifier type is in modifierMaskMeaning);
//   2. card 62E's effectors sample a field at clone positions (fieldValue, fieldValues: plain functions of a FieldDef);
//   3. the Field to Attribute node (core/nodes/KindsFieldAttr.cpp) samples it into point or face attributes.
//
// No Qt. Answers in English (for the AI client).

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"
#include "core/Deform.h"
#include "core/ObjectInfo.h"
#include "core/PatchDrape.h"

namespace dn {

class Document;
struct Object;
struct Modifier;
struct ModifierStack;
enum class ModKind;
using ObjectId = std::uint64_t;

namespace nodes::measure {
class RayTree;
}

enum class FieldKind { Sphere, Box, Linear, Radial, Curve, Object, Noise, Image };
enum class FieldBlend { Add, Multiply, Max, Min, Subtract, Invert };

const char* fieldKindName(FieldKind k);
const char* fieldBlendName(FieldBlend b);
std::optional<FieldKind> fieldKindNamed(const std::string& name);  // any case
std::optional<FieldBlend> fieldBlendNamed(const std::string& name);

// One layer. Its place: `frame` (origin = Center / Origin; z = Radial's axis, Image's projection; x = Radial's start
// direction, Image's width; Box's axes).
struct FieldLayer {
    std::string id;  // "f1", "f2" ... stable within the field object
    FieldKind kind = FieldKind::Sphere;
    FieldBlend blend = FieldBlend::Max;
    bool enabled = true;
    double strength = 1;
    std::vector<ON_2dPoint> remap;  // empty: none
    double clampMin = 0, clampMax = 1;
    // Its own value eased (3t² - 2t³: flat at 0 and at 1) before the remap: on by default for the falloff kinds (Sphere,
    // Box, Radial, Curve, Object), off for Linear, Noise and Image. A mask with no kink is also much quicker to follow
    // for a deformation worked out fine (no points crowding where the slope jumps).
    bool smooth = true;
    ON_Plane frame = ON_Plane::World_xy;
    double radius = 5, falloff = 5;      // Sphere, Box (falloff), Radial (Distance), Curve, Object
    ON_3dVector size = ON_3dVector(10, 10, 10);  // Box: full sizes along the frame's axes
    ON_3dPoint start = ON_3dPoint::Origin, end = ON_3dPoint(10, 0, 0);  // Linear
    bool angleMode = true;               // Radial: Angle (true) or Distance
    double angle = 360;                  // Radial: the sweep, degrees
    std::shared_ptr<const ON_Curve> curve;       // Curve (a copy)
    std::shared_ptr<const ON_Geometry> target;   // Object (a copy)
    ON_UUID targetUuid = ON_nil_uuid;            // Curve / Object: the object it was taken from (nil: given as geometry)
    double scale = 5;                    // Noise: the size of its features
    int seed = 1, octaves = 1;           // Noise
    std::shared_ptr<const GrayImage> image;  // Image (at most 256 x 256)
    std::string imageName;                   // Image: the file it was read from (for words only)
    double width = 10, height = 10;          // Image
    // Object: the target's triangles, made when first needed (not saved; shared between copies of the layer).
    mutable std::shared_ptr<const nodes::measure::RayTree> tree;
    bool operator==(const FieldLayer& o) const;
};

// A field object's field: its layers, in order.
struct FieldDef {
    std::vector<FieldLayer> layers;
    int nextId = 1;
    bool operator==(const FieldDef& o) const { return layers == o.layers && nextId == o.nextId; }
};

// ---- values -------------------------------------------------------------------------------------------------------------

// One layer's own value at `p` (0 .. 1, before Smooth, remap, clamp and blending).
double layerRaw(const FieldLayer& l, const ON_3dPoint& p);
// One layer's value after Smooth, its remap curve and its clamp.
double layerValue(const FieldLayer& l, const ON_3dPoint& p);
// How a blend mode puts `v` on `acc`.
double blendValues(FieldBlend b, double acc, double v);
// The field's value at `p` (0 .. 1). 62E's effectors call this (or fieldValues) at clone positions.
double fieldValue(const FieldDef& f, const ON_3dPoint& p);
std::vector<double> fieldValues(const FieldDef& f, const std::vector<ON_3dPoint>& pts);
// A layer of kind `k` with defaults round `box` (the selection's box, or a 10-unit cube at the origin): a sphere round
// its middle, a linear ramp along its longest side ...
FieldLayer defaultFieldLayer(FieldKind k, const ON_BoundingBox& box);
// The box where the field is worth showing (the layers' extents together).
ON_BoundingBox fieldExtent(const FieldDef& f);
// The field moved, turned or scaled (a uniform scale scales the lengths; a non-uniform one keeps them, moving the places).
FieldDef transformedField(const FieldDef& f, const ON_Xform& xf);

// ---- values set by name (commands, MCP, the handles) ---------------------------------------------------------------------

// A layer's value from typed text: Blend, Strength, On, Smooth, Remap ("0,0;0.5,1;1,0" or None), ClampMin, ClampMax, Center,
// Radius, Falloff, Size, Start, End, Axis, Mode (Angle | Distance), Angle, Curve / Target ("#id"), Scale, Seed, Octaves,
// Origin, Width, Height, Image (a picture file, read by `readImage`). False with `why` for an unknown name or a value
// that does not fit. `doc` may be null (no "#id").
bool setFieldParam(FieldLayer& l, const std::string& name, const std::string& value, const Document* doc, std::string& why,
                   const std::function<std::optional<GrayImage>(const std::string&)>& readImage = {});
// The names a kind takes (the common ones first).
std::vector<std::string> fieldParamNames(FieldKind k);
// A layer index by id ("f2"), index ("1") or a kind only one layer has; -1 when none.
int fieldLayerIndex(const FieldDef& f, const std::string& idOrIndex);

// ---- the handles in the viewports -------------------------------------------------------------------------------------------

struct FieldHandle {
    std::string layer;  // the layer's id
    std::string name;   // center, radius, falloff, corner, start, end, scale, origin
    ON_3dPoint at;
    ON_3dPoint anchor = ON_3dPoint::UnsetPoint;  // drawn joined to this (a radius to its centre ...), unset: none
};
std::vector<FieldHandle> fieldHandles(const FieldDef& f);
// The field with one handle moved to `to` (a centre moves the layer, a radius handle sets the radius to its distance
// ...). False when there is no such handle.
bool moveFieldHandle(FieldDef& f, const std::string& layer, const std::string& handle, const ON_3dPoint& to);

// ---- the object -------------------------------------------------------------------------------------------------------------

// The field an object's geometry carries (null: it is no field object).
std::shared_ptr<const FieldDef> fieldOf(const ON_Geometry& g);
bool isField(const ON_Geometry& g);
// The field object's geometry: the gradient preview (a point cloud, about `points` samples over fieldExtent, coloured by
// value) carrying the field.
std::shared_ptr<ON_PointCloud> fieldGeometry(const FieldDef& f, int points = 6000);
// The colour of a value on the preview's ramp (blue 0, cyan, green, yellow, red 1).
ON_Color fieldColour(double v);
// A new field object (part of the open undo step); 0 when it could not be added.
ObjectId addField(Document& doc, const FieldDef& f, const std::string& name = std::string());
// The field object given a new field (one change of the open undo step; the modifier layers it masks follow).
bool setField(Document& doc, ObjectId id, const FieldDef& f, std::string* why = nullptr);

// ---- masks on modifier layers (card 62A's stacks) -------------------------------------------------------------------------

// What a mask's value means for each modifier type (for the guide, get_object and the doc).
const char* modifierMaskMeaning(ModKind k);
// setParam's "Mask": "#id" (a field object), "None" (no mask). The layer keeps the field's uuid and a copy of the field.
bool setMaskParam(Modifier& m, const std::string& value, const Document* doc, std::string& why);
// A morph whose movement at each point is scaled by the field's value there (at the point before the layer moves it).
Morph maskedMorph(const FieldDef& f, const Morph& m);
// The copies a copying layer (Mirror, Repeat, RadialRepeat, RepeatAlongCurve) keeps: the first (identity) always, the
// others where the field's value at the copy's centre is at least 0.5.
std::vector<ON_Xform> maskedCopies(const FieldDef& f, const ON_Geometry& input, const std::vector<ON_Xform>& xfs);
// A result whose control points (or mesh vertices, SubD vertices) match the input's one for one, each blended back
// toward the input by the field's value at the input's point (Smooth, MorphBlend); null when they do not match.
std::unique_ptr<ON_Geometry> maskBlended(const FieldDef& f, const ON_Geometry& input, const ON_Geometry& output, double tol);
// Whether a modifier type's mask works by maskBlended on its result (applied after the layer by evaluateStack).
bool maskBlendsResult(ModKind k);
// The field's value at the middle of `g`'s bounding box (Shell's thickness is scaled by it).
double maskAtCentre(const FieldDef& f, const ON_Geometry& g);
// The edges of `b` a masked Fillet / Chamfer keeps: those whose middle has a value of at least 0.5.
std::vector<int> maskedEdges(const FieldDef& f, const ON_Brep& b, const std::vector<int>& edges);
// The objects whose modifier layers this field object masks (by id).
std::vector<ObjectId> maskedBy(const Document& doc, ObjectId field);
// After the field object changed (Document::replace calls it): the layers it masks take the new field and their objects
// are worked out again, in the open undo step.
void fieldAfterReplace(Document& doc, ObjectId field);
// While a handle is dragged: the masked objects shown with this field, worked out coarse, nothing recorded (`objects`:
// those shown, and their geometry before, to put back). Returns how many were shown.
int showMaskedLive(Document& doc, ObjectId field, const FieldDef& f, std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>>* before = nullptr);

// ---- the 3dm file and words ----------------------------------------------------------------------------------------------------

bool writeField(ON_BinaryArchive& a, const FieldDef& f);
std::shared_ptr<FieldDef> readField(ON_BinaryArchive& a);
// The field as get_object and fields op=list give it: layers [{id, kind, blend, on, strength, values {...}}], handles.
Info fieldInfo(const FieldDef& f, const Document* doc = nullptr);
// A layer in one line ("f1 Sphere Max: Center=0,0,0 Radius=5 Falloff=5").
std::string fieldLayerText(const FieldLayer& l);
// Every kind with its values and the sentences that ask for it (fields op=kinds).
Info fieldKindsInfo();
// A mask in words for get_object ("field object 7 (Sphere)"; "field (object gone; its last shape kept)").
std::string maskText(const Modifier& m, const Document* doc);

}  // namespace dn
