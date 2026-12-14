// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62A (docs/commands/batch62_live_modeling.md, "62A 修改器堆栈"): a modifier stack on any object (NURBS curves and
// surfaces, polysurfaces, SubD, meshes). The idea is the public one of a modifier stack in 3ds Max, Maya and C4D (only the
// concept; names, behaviour and code are our own).
//
// The object keeps its *base* (the geometry as it was before any modifier, still editable) and a list of layers applied
// to it in order. Object::geometry is always the result (what is drawn, picked, measured and written to the 3dm file, so
// Rhino opens the result); the base and the layers are DNURBS's own user data (DesignData 1.2, core/ObjectDesign.cpp).
//
// Every layer reuses an existing one-shot operation, with no new geometry algorithm:
//   Bend, Twist, Taper     core/Deform.h (bendMorph, twistMorph, taperMorph), as the Bend / Twist / Taper commands
//   Cage                   a box cage (ON_MorphControl, core/Cage.h's makeCage); its moved points kept in the layer
//   Flow                   along a curve (CurveFlow, Flow) or a surface (SurfaceFlow, FlowAlongSrf)
//   Shell                  thickened: OffsetSrf Solid=Yes (a surface), Shell (a closed polysurface), OffsetMesh Solid=Yes
//                          (a mesh), OffsetSubD Solid=Yes (a SubD)
//   Mirror                 mirrored, with the original kept (symmetry) or not; pieces that touch joined
//   Repeat, RadialRepeat,  arrays: linear (Array), polar (ArrayPolar), along a curve (ArrayCrv); copies that touch joined
//   RepeatAlongCurve
//   Smooth                 Smooth (curves, surfaces, meshes), SubDRelax (SubD)
//   Fillet, Chamfer        FilletEdge / ChamferEdge by the edges' lasting names (card 60A: "side.north|top")
//   Boolean                card DCUT (core/DrawCut.h): a cutter (a closed solid, the copy kept in the layer; Cutter= its
//                          object's ID) taken away, added or kept where it meets (booleanSets; MeshBoolean on a mesh)
//   SdfRegion              card 54B (core/SdfRegion.h): an SDF object's shape worked into this one only where the mask
//                          field says (Displace along the normal, or Replace through card 54A's engine)
//   Conform                card BASE-A (core/Conform.h): put onto a guide object (a base surface), following it when it
//                          changes; details (panels, shut lines, lamps, ribs) made on a clean base
//   MorphBlend             card 62C: blends the shape toward up to three targets of the same topology by weight (a SubD's
//                          or a mesh's versions, curves or surfaces with the same control points); weight 0 and 1 give the
//                          shapes exactly
// Type and parameter names follow the SDF modifiers where they mean the same thing (sdf.md: Twist Degrees, Shell
// Thickness, Repeat Spacing / Count / Axis, RadialRepeat Count, Mirror Axis); the SDF implementation is not touched.
//
// Each layer has a stable id ("m1", "m2" ...; never reused within the object), named and typed parameters, an on/off
// switch; it can be moved, edited, removed, and collapsed (it and every layer before it baked into the base). Collapsing
// the whole stack bakes the object.
//
// Speed: each layer's result is cached on the stack. A stack is immutable once on an object (undo keeps the old one, with
// its caches, so undo and redo cost nothing); an edit makes a new stack that shares the caches of the layers before the
// one edited, so changing layer N works out layers N and after only. Dragging a value works coarse (deformations followed
// within a share of the object's size, as the commands' previews), letting go works fine (the model's tolerance), as SDF's
// Coarse / Resolution.
//
// Made to grow (not built here):
//   62B reference copies share a base and the first N layers between objects (done: ModifierStack::shareKey, shared,
//       placement; carryStack, makeUnique, syncSharers below): the base and the layers are values held by shared
//       pointers, and a cache holds the result of a prefix, so the sharers hold the same first N caches.
//   62C named expressions drive any layer's parameter: parameters are named and typed (ModParam), addressed by the layer's
//       stable id and the parameter's name ("m2.Degrees", paramPath), and set through one function (setParam). Done:
//       stackNumber / setStackNumber below are the hook core/LiveParams.h binds a document parameter's expression to.
//
// History (between objects, core/History.h) and the stack (inside one object) stay separate (the user, 2026-11-29); the
// Properties panel shows them together.
//
// No Qt. Answers in English (for the AI client).

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"
#include "core/ObjectInfo.h"
#include "core/PartNames.h"

namespace dn {

class Document;
struct Object;
struct FieldDef;  // card 62D (core/Fields.h)
using ObjectId = std::uint64_t;

enum class ModKind { Bend, Twist, Taper, Cage, Flow, Shell, Mirror, Repeat, RadialRepeat, RepeatAlongCurve, Smooth, Fillet, Chamfer, MorphBlend, Boolean, SdfRegion, Conform };
enum class ModParamType { Number, Integer, Bool, Point, Vector, Text, Points, Geometry, Plane };

// A parameter's value (only the field of its type is used).
struct ModParam {
    std::string name;
    ModParamType type = ModParamType::Number;
    double number = 0;  // Number, Integer
    bool flag = false;
    ON_3dPoint point = ON_3dPoint::Origin;
    ON_3dVector vector = ON_3dVector::ZAxis;
    std::string text;
    std::vector<ON_3dPoint> points;
    std::shared_ptr<const ON_Geometry> geometry;  // a curve or surface the layer uses (Flow's, RepeatAlongCurve's), a copy
    ON_Plane plane = ON_Plane::World_xy;
    bool operator==(const ModParam& o) const;
};

// What a kind's parameter is: its name, type, what it means, its default, a range for a slider (min < max), and whether it
// is a length (scaled when the object is scaled).
struct ModParamSpec {
    const char* name;
    ModParamType type;
    const char* about;
    double min = 0, max = 0;
    bool length = false;
};
struct ModKindSpec {
    ModKind kind;
    const char* name;   // the type's name as typed and saved ("Bend")
    const char* about;  // one line
    bool done = true;   // false: registered, not done yet (MorphBlend, card 62C)
    std::vector<ModParamSpec> params;
};
const std::vector<ModKindSpec>& modifierKinds();
// Card 58H (batch46 line 259): the modifier kinds plain words ask for, best first, for find_commands. A query that says
// "modifier" (stack, live, non-destructive, 修改器) gives the kinds its other words match (all of them when none do);
// otherwise only a kind named by one of its words ("twist", "taper", "cage").
std::vector<const ModKindSpec*> modifierKindsForQuery(const std::string& query);
const ModKindSpec& modifierKind(ModKind k);
const char* modifierKindName(ModKind k);
// The kind by name (any case; also "Array" = Repeat, "ArrayPolar" = RadialRepeat, "ArrayCrv" = RepeatAlongCurve,
// "Symmetry" = Mirror, "Thicken" / "OffsetSrf" = Shell, "FlowAlongSrf" = Flow, "Relax" = Smooth).
std::optional<ModKind> modifierKindNamed(const std::string& name);
const char* modParamTypeName(ModParamType t);

// One layer.
struct Modifier {
    std::string id;       // stable within the object: "m1", "m2" ...
    ModKind kind = ModKind::Bend;
    bool enabled = true;
    std::vector<ModParam> params;
    // Card 62D (core/Fields.h): an optional mask, a field object (by its uuid) whose value 0..1 at each place scales how
    // strongly this layer works there (what that means for each type: modifierMaskMeaning). `maskField` is the field as
    // it was last taken, so the stack stays a value; Document::replace of the field object gives the layers it masks the
    // new one (fieldAfterReplace). Set through setParam's "Mask" ("#id", "None").
    ON_UUID mask = ON_nil_uuid;
    std::shared_ptr<const FieldDef> maskField;
    const ModParam* param(const std::string& name) const;  // any case
    ModParam* param(const std::string& name);
    double number(const std::string& name, double fallback = 0) const;
    bool operator==(const Modifier& o) const
    {
        return id == o.id && kind == o.kind && enabled == o.enabled && params == o.params && mask == o.mask && maskField == o.maskField;
    }
};

// The stack: the base, its faces' lasting names when it was taken (for Fillet / Chamfer edges by name), the layers, and
// whether the base is being edited (the object then shows the base, and edits to it go to the base).
struct ModifierStack {
    std::shared_ptr<const ON_Geometry> base;
    std::shared_ptr<const PartNames> baseNames;
    std::vector<Modifier> layers;
    bool editingBase = false;
    int nextId = 1;
    // The result after each layer (a layer turned off passes its input on); empty entries are worked out when needed.
    struct Cached {
        std::shared_ptr<const ON_Geometry> geometry;
        bool fine = false;
        std::string problem;  // why this layer passed its input on unchanged (empty: it did its work)
        std::string note;     // card 54B: what the layer did, in words (SdfRegion: the mode used and why)
    };
    mutable std::vector<Cached> cache;
    // 62B: how many of the first layers two stacks have the same (with the same base geometry, by pointer); their caches
    // can be shared.
    static size_t sharedPrefix(const ModifierStack& a, const ModifierStack& b);

    // ---- card 62B: reference copies (docs/commands/batch62_live_modeling.md, "62B 参考副本") ----
    // Objects whose stacks have the same `shareKey` share the base and the first `shared` layers: a change to the base or
    // to one of those layers on any of them is made on all of them, in the same undo step (applyStack, and
    // Document::replace while the base is edited). The base and the shared layers stay in the shared frame (where the
    // original was when it was first copied); each object's `placement` takes the shared part's result from there to its
    // own place, and its own layers (from `shared` on) work after it, in the model's frame. A move, turn or scale of a
    // reference copy changes its placement only.
    // An unshared stack keeps a placement (and `shared` as the place it applies) only after MakeUnique of a copy placed by
    // a transform that is not a similarity (a non-uniform scale), so its shape stays as it was.
    std::string shareKey;
    size_t shared = 0;
    ON_Xform placement = ON_Xform::IdentityTransformation;
    // Whether the placement is used (shared, or placed by MakeUnique): a transform then changes the placement.
    bool placed() const { return !shareKey.empty() || !placement.IsIdentity(); }
    // The shared part's result placed (worked out when needed; kept with what it was made from).
    struct Placed {
        std::shared_ptr<const ON_Geometry> from, geometry;
        ON_Xform xf = ON_Xform::IdentityTransformation;
    };
    mutable Placed placedCache;
};

// ---- making and changing stacks (each a new stack; the one given is not changed) --------------------------------------

// The object's stack, or a new one with the object's geometry as the base (and its faces' names).
std::shared_ptr<ModifierStack> stackOf(const Document& doc, const Object& o);
// A copy that keeps the caches of layers before `from` (the ones at and after it are worked out again).
std::shared_ptr<ModifierStack> editedCopy(const ModifierStack& s, size_t from);
// A layer of kind `k` with defaults that suit `input` (the geometry it will work on: Bend along its longest side, Twist
// and Taper along its height, a cage round it ...). `cplane`: the construction plane (Flow, RepeatAlongCurve).
Modifier defaultModifier(ModKind k, const ON_Geometry& input, const ON_Plane& cplane);
// Card 77J (62B): a Bend or Twist added to a reference copy (a stack with a shareKey) after its shared layers gets
// FollowHeight on, so its spine reaches the top of a base made taller later. True when it set it.
bool followBaseHeight(Modifier& m, const ModifierStack& s);
// Sets one parameter from typed text ("45", "Yes", "1,2,3", "1,0,0;0,1,0" for points, "#12" for an object's geometry
// through `doc`). False with `why` for an unknown name or a value that does not fit. Bend also takes Through= (a point the
// bent spine passes through, as the Bend command takes it: turned into Degrees and Direction); Cage takes Point<i>=x,y,z
// (one of its points). `doc` may be null (no "#id").
bool setParam(Modifier& m, const std::string& name, const std::string& value, const Document* doc, std::string& why);
// "m2.Degrees" (62C addresses parameters so): the layer's index and the parameter's name; -1 when there is no such layer.
int layerIndex(const ModifierStack& s, const std::string& idOrIndex);
std::string paramPath(const Modifier& m, const std::string& param);

// ---- card 62C: the hook a document parameter binds to (core/LiveParams.h) ----------------------------------------------
// The number at `path` ("m2.Degrees": the layer's id or index, a dot, the parameter's name) on the object's stack (a Bool
// as 1 or 0); nothing, with `why`, when there is no such layer or number parameter.
std::optional<double> stackNumber(const Object& o, const std::string& path, std::string* why = nullptr);
// Sets it (a Bool: not 0 is Yes; an Integer rounded) and works the stack out again from that layer, as one change of the
// open undo step. Unchanged values change nothing (true). False with `why` for a bad path or a result that cannot be made.
bool setStackNumber(Document& doc, ObjectId id, const std::string& path, double value, std::string* why = nullptr);

// ---- working it out ---------------------------------------------------------------------------------------------------

struct StackResult {
    std::shared_ptr<const ON_Geometry> geometry;  // the result (null only when there is no base)
    std::vector<std::string> problems;            // "m3 Fillet: edge 'x' not found; passed on unchanged" ...
    int computed = 0;                             // layers worked out this time (the rest came from the cache)
};
// The result. `fine` false: dragging (coarse); a cached layer worked out coarse is worked out again when `fine`.
StackResult evaluateStack(const ModifierStack& s, double tol, bool fine);
// One layer applied to `input` (exposed for tests). Null with `why` when it could not be done.
std::unique_ptr<ON_Geometry> applyModifier(const Modifier& m, const ON_Geometry& input, const ModifierStack& s, double tol, bool fine,
                                           std::string& why);
// Bend's through point for Degrees and Direction (the point half way along the bent spine), and back.
ON_3dPoint bendThrough(const ON_3dPoint& start, const ON_3dPoint& end, double degrees, const ON_3dVector& direction);
bool bendDegreesFor(const ON_3dPoint& start, const ON_3dPoint& end, const ON_3dPoint& through, double& degrees, ON_3dVector& direction);

// ---- on the document --------------------------------------------------------------------------------------------------

// The object given this stack (null: none) and its result as its geometry (the base while it is edited), as one change of
// the open undo step. False with `why` when the result could not be made.
bool applyStack(Document& doc, ObjectId id, std::shared_ptr<const ModifierStack> s, std::string* why = nullptr,
                std::vector<std::string>* problems = nullptr);
// While dragging: the object shown with this stack worked out coarse, nothing recorded for undo (the stack on the object
// is not changed). Let go: applyStack (fine) in an undo step.
bool showLive(Document& doc, ObjectId id, const ModifierStack& s);
// Collapse: layers 0 .. `upTo` baked into the base (the later layers stay); upTo the last layer (or -1 with no layers
// left): the whole stack baked, the object is an ordinary object again.
bool collapseStack(Document& doc, ObjectId id, int upTo, std::string* why = nullptr);
// Editing the base: on, the object shows its base and edits go to it; off, the stack is worked out on it again.
bool setEditingBase(Document& doc, ObjectId id, bool on, std::string* why = nullptr);

// Called by Document::replace for an object with a stack: the stack after the object's geometry was replaced by
// `incoming` (`xf`: the transform that made it, for a move, turn, mirror, scale). While the base is edited, `incoming` is
// the new base. A transform moves the base, the layers' points, directions and curves with it (and scales lengths with a
// uniform scale). Any other edit of the result bakes the stack: null.
std::shared_ptr<const ModifierStack> stackAfterReplace(const ModifierStack& s, const ON_Geometry& incoming, const ON_Xform* xf, double tol);
// Card BASE-A: whether the stack has a Conform layer on (its result depends on another object, the guide, and on where the
// object is: after a move the result is worked out again, not moved).
bool stackFollowsGuide(const ModifierStack& s);
// The objects whose stacks were baked by an edit of their result (Document::replace), the latest last; taken (cleared).
std::vector<ObjectId> takeBakedByEdit();
void noteBakedByEdit(ObjectId id);
// What the 3dm file keeps as the object's geometry: its result (worked out when the base is being edited).
std::shared_ptr<const ON_Geometry> fileGeometry(const Object& o, double tol);

// ---- card 62B: reference copies ------------------------------------------------------------------------------------------

// What the object shows while its base is edited: the base, placed (a reference copy's base is in the shared frame).
std::shared_ptr<const ON_Geometry> shownBase(const ModifierStack& s);
// The other objects that share this object's base (and its first `shared` layers), by id; empty when it is no reference
// copy or the others are gone.
std::vector<ObjectId> sharersOf(const Document& doc, ObjectId id);
// The stack as a whole object moved, turned, mirrored or scaled by `xf` (a placed stack: its placement and its own layers;
// otherwise the base and every layer, as 62A does for a transform).
std::shared_ptr<ModifierStack> transformedStack(const ModifierStack& s, const ON_Xform& xf);
// The stack on its own (MakeUnique): no key; the placement folded into the base and the shared layers when it is a
// similarity (the shape stays the same), else kept.
std::shared_ptr<ModifierStack> uniqueStack(const ModifierStack& s);
// After `to` was added as `from`'s copy transformed by `xf` (Copy, the arrays): `to` gets `from`'s stack, an unshared
// copy (reference false; nothing when `from` has none), or shared with `from` (reference true: `from` joins a new share
// group with all its layers shared when it is in none; a copy of a reference copy joins its group, sharing what it shares,
// with its own layers carried as the copy's own). Part of the open undo step.
bool carryStack(Document& doc, ObjectId from, ObjectId to, const ON_Xform& xf, bool reference, std::string* why = nullptr);
// A reference copy of `from` placed by `xf`: a new object (layer, colour, linetype and name of `from`) sharing its base and
// layers; 0 with `why` when it could not be made. Part of the open undo step. The hook for card 62E's cloner (a source
// made of reference copies) and for anything else that wants a copy that follows its original.
ObjectId addReferenceCopy(Document& doc, ObjectId from, const ON_Xform& xf, std::string* why = nullptr);
// MakeUnique: the object no longer shares (its shape stays). False with `why` when it is no reference copy.
bool makeUnique(Document& doc, ObjectId id, std::string* why = nullptr);
// Called by Document::replace after the object's stack changed there (`before`: its stack before): an edit of a shared
// base is made on the other sharers too.
void syncSharers(Document& doc, ObjectId id, const ModifierStack* before);
// "shares base and first 2 layers with objects 12, 15, 18" (empty when it shares with none).
std::string sharingText(const Document& doc, const Object& o);

// ---- card MOD-EDGES: a layer's edges (or faces) picked on the shape it works on ---------------------------------------
// A person picks Fillet's and Chamfer's edges (Shell's open faces) in the view (ModifierParts, core/commands/
// ModifierPartsCommand.cpp, the Properties panel's Pick... button) on the layer's input, the stack worked out up to the
// layer before, so the edges are the ones the layer acts on even when it fails or is already applied. The picks are kept as
// the lasting names the layer resolves (partNames), so they survive edits of the layers before as the typed names do.

// What a kind's parameter names: 1 edges (Fillet / Chamfer Edges), 2 faces (Shell Open), 0 nothing to pick.
int modParamParts(ModKind k, const std::string& param);
// The geometry layer `layer` works on (the stack's result before it; layer == the number of layers: what a layer added at
// the end would get), worked out fine. `shown`: where it is in the model (a reference copy's shared layers placed);
// otherwise as the layer gets it. Null when there is no base.
std::shared_ptr<const ON_Geometry> layerInput(const ModifierStack& s, size_t layer, double tol, bool shown = true);
// The lasting names of these edges (faces) of the layer's input, as the layer's parameter takes them ("side.north|top");
// an index the input does not have is left out. Empty when the input is no polysurface.
std::vector<std::string> layerPartNames(const ModifierStack& s, size_t layer, const std::vector<int>& parts, bool faces, double tol);
// The edges (faces) of the layer's input that `list` names (names or indices, comma separated); empty with `why` when one
// is not there.
std::vector<int> layerPartIndices(const ModifierStack& s, size_t layer, const std::string& list, bool faces, double tol, std::string& why);
// The parameter set to the names of these parts of the layer's input, the stack worked out again from the layer, as one
// change of the open undo step. False with `why` for no such layer or parameter.
bool setLayerParts(Document& doc, ObjectId id, size_t layer, const std::string& param, const std::vector<int>& parts, std::string* why = nullptr);
// The edges picked on their own on object `id` (Ctrl+Shift click, select_parts), as names on the input of a layer added at
// the end of `s` (its stack): a new Fillet or Chamfer starts with them. Empty when none are picked there.
std::string pickedEdgeNames(const Document& doc, const ModifierStack& s, ObjectId id);
// Whether the layer is waiting for its parts to be picked (Fillet or Chamfer with no edges given): the panel says what to
// do there instead of the problem's words for the AI client.
bool layerNeedsParts(const Modifier& m);

// ---- the 3dm file (inside DesignData 1.2) -----------------------------------------------------------------------------
bool writeModifierStack(ON_BinaryArchive& a, const ModifierStack& s);
std::shared_ptr<ModifierStack> readModifierStack(ON_BinaryArchive& a);

// ---- for MCP and the panel ----------------------------------------------------------------------------------------------
// A parameter's value in words ("45", "Yes", "1,2,3", "curve (12 points)").
std::string paramText(const ModParam& p);
// The stack as get_object and modifiers op=list give it: base, editing_base, layers [{id, type, on, params {...},
// problem}], and how to change them.
// With `doc` (62B): a reference copy's sharing too (sharing, shared_with, shared_layers; each shared layer marked).
Info modifiersInfo(const Object& o, const Document* doc = nullptr);
// Every kind with its parameters (modifiers op=types).
Info modifierKindsInfo();

}  // namespace dn
