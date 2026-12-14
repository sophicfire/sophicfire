// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62E (docs/commands/batch62_live_modeling.md, "62E 克隆器和效果器"): cloners and effectors. The ideas are the public
// ones of cloners and effectors as C4D, 3ds Max and Maya document them (clones laid out by a mode, then changed layer by
// layer by effectors, each effector weighted by a falloff field); names, behaviour and code are our own.
//
// A cloner is an ordinary document object: a block instance (ON_InstanceRef) of its own "container" block, whose members
// are block instances of one "variant" block per source object, each placed where a clone goes. So the clones are drawn
// as block instances (the pieces' meshes made once, shared by every clone; 10 000 clones stay quick), and Rhino opens the
// cloner as a block instance holding the clones as block instances (nested). The cloner itself (its mode, values,
// sources and effectors) is DNURBS's own user data on the instance (ClonerData), saved in the 3dm file.
//
// Modes lay the clones out:
//   Linear     Count clones Spacing apart along Direction from Origin
//   Radial     Count clones round Origin (Radius, Angle swept, about Normal); Align turns each to face out
//   Grid       CountX x CountY x CountZ, SpacingX / SpacingY / SpacingZ apart (1D, 2D or 3D) from Origin
//   Honeycomb  rows of CountX (SpacingX apart), CountY rows, every other row shifted half a step; in Plane XY, XZ or YZ
//   Curve      Count clones evenly along a curve (Curve=#id); Align turns their X axis along it
//   Surface    Count clones scattered on a surface, polysurface, mesh or SubD (Surface=#id): card 44A's Scatter on
//              Surface, the same Seed giving the same places; Align stands them on its normal
//   Object     on an object's points or faces' middles (Object=#id, Where=Points | Faces); Align stands them on its normal
// Several sources are the clones' variants, used in turn (Variants=Turn), at random (Random, by Seed) or chosen by a
// field's value (Field, VariantField=#<field object>: 0 .. 1 split evenly among them), or all the first (First: effectors
// switch them).
//
// Effectors are stacked on the cloner and work in order, each on every clone's position, rotation, scale, variant,
// visibility and colour. Each has a value v (0 .. 1) at each clone and an amount a (Strength, times its Mask field's value
// at the clone, when it has one):
//   Random   v at random by Seed (Position and Rotation get -1 .. 1 on each axis)
//   Index    v from 0 at the first clone to 1 at the last (a ramp; Reverse=Yes the other way)
//   Field    v the field's value at the clone (Field=#<field object>, card 62D)
//   Aim      turns each clone's Axis toward Target (or an object's middle) by a
//   Push     pushes clones apart where they overlap (Distance between centres, 0: from their sizes), Iterations times
//   Snap     moves each clone onto the nearest point of a surface (Surface=#id), Align stands it on the normal there
// and every kind then applies, with v and a: Position (moved a·v·Position), Rotation (degrees about its own axes,
// a·v·Rotation), ScaleFrom / ScaleTo (scaled by lerp(ScaleFrom, ScaleTo, v), mixed in by a), Variant (k > 0: switched to
// variant k, 1-based, where a·v ≥ Threshold), Hide (hidden where a·v ≥ Threshold) and Colour (mixed toward it by a·v).
//
// The values are named and typed as the modifier stack's (ModParam, core/Modifiers.h), so the same ops change them (MCP's
// modifiers tool on a cloner: list, types, add, set, move, toggle, remove; layer="cloner" is the cloner's own values,
// "e1" ... the effectors), and card 62C's links drive them (stackNumber / setStackNumber with "Count", "e1.ScaleTo").
//
// The same code works out the clones for the document object and for the cloner.* and effector.* nodes
// (core/nodes/KindsCloner.cpp): computeClones on a ClonerDef.
//
// Editing a source (any change of its geometry, a 62B reference copy following its original too) makes its variant block
// again, so every clone follows; changing a field, curve, surface or object a cloner uses works it out again. Bake turns
// the clones into plain block instances or plain objects.
//
// No Qt. Answers in English (for the AI client).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Modifiers.h"
#include "core/ObjectInfo.h"

namespace dn {

class Document;
struct Object;
struct FieldDef;
using ObjectId = std::uint64_t;

enum class ClonerMode { Linear, Radial, Grid, Honeycomb, Curve, Surface, Object };
enum class EffectorKind { Random, Index, Field, Aim, Push, Snap };

const char* clonerModeName(ClonerMode m);
const char* effectorKindName(EffectorKind k);
std::optional<ClonerMode> clonerModeNamed(const std::string& name);      // any case ("Polar", "Array" too)
std::optional<EffectorKind> effectorKindNamed(const std::string& name);  // any case ("Ramp" = Index, "Target" = Aim ...)

// A parameter's spec: name, type, what it means, its default (as typed), a slider range (min < max), whether it is a
// length (scaled with the cloner), and the modes it is used in (bit 1 << int(ClonerMode); 0: every mode, or an effector's).
struct ClonerParamSpec {
    const char* name;
    ModParamType type;
    const char* about;
    const char* value;
    double min = 0, max = 0;
    unsigned modes = 0;
};
const std::vector<ClonerParamSpec>& clonerParamSpecs();
// An effector kind's own parameters, then the ones every kind has (Strength, Mask, Position ... Threshold).
const std::vector<ClonerParamSpec>& effectorParamSpecs(EffectorKind k);
const char* clonerModeAbout(ClonerMode m);
const char* effectorKindAbout(EffectorKind k);
// The names a mode uses (its own, then Variants, Seed, VariantField).
std::vector<std::string> clonerModeParamNames(ClonerMode m);

// One effector layer.
struct Effector {
    std::string id;  // "e1", "e2" ... stable within the cloner
    EffectorKind kind = EffectorKind::Random;
    bool enabled = true;
    std::vector<ModParam> params;
    const ModParam* param(const std::string& name) const;  // any case
    ModParam* param(const std::string& name);
    double number(const std::string& name, double fallback = 0) const;
    bool operator==(const Effector& o) const { return id == o.id && kind == o.kind && enabled == o.enabled && params == o.params; }
};

// A source: the object (by its lasting id), the variant block made from it, the geometry it was made from (to see when
// the source changed) and that geometry's anchor (its box's middle: what goes where a clone goes).
struct ClonerSource {
    ON_UUID object = ON_nil_uuid;
    ON_UUID block = ON_nil_uuid;
    std::shared_ptr<const ON_Geometry> from;
    bool operator==(const ClonerSource& o) const { return object == o.object && block == o.block && from == o.from; }
};

// One clone: where it is, its own axes (orthonormal), its scale along them, its variant (0-based), whether it is shown and
// its colour (UnsetColor: the cloner's).
struct Clone {
    int index = 0;
    ON_3dPoint p = ON_3dPoint::Origin;
    ON_3dVector x = ON_3dVector::XAxis, y = ON_3dVector::YAxis, z = ON_3dVector::ZAxis;
    ON_3dVector s = ON_3dVector(1, 1, 1);
    int variant = 0;
    bool visible = true;
    ON_Color colour = ON_Color::UnsetColor;
    // T(p) · R(x, y, z) · S(s): a variant's geometry (anchored at the origin) put where the clone is.
    ON_Xform xf() const;
};

struct ClonerDef {
    ClonerMode mode = ClonerMode::Grid;
    std::vector<ModParam> params;  // every mode's (each mode reads its own)
    std::vector<ClonerSource> sources;
    std::vector<Effector> effectors;
    int nextId = 1;
    ON_UUID container = ON_nil_uuid;  // the block holding the clones
    const ModParam* param(const std::string& name) const;
    ModParam* param(const std::string& name);
    double number(const std::string& name, double fallback = 0) const;
    // The clones worked out last (not saved; computeClones fills it when asked through clonesOf).
    mutable std::shared_ptr<const std::vector<Clone>> result;
    bool operator==(const ClonerDef& o) const
    {
        return mode == o.mode && params == o.params && sources == o.sources && effectors == o.effectors && nextId == o.nextId &&
               container == o.container;
    }
};

// A cloner with every parameter at its default (Origin and the like set by the caller).
ClonerDef defaultCloner(ClonerMode mode);
Effector defaultEffector(EffectorKind k);

// ---- values set by name (commands, MCP, nodes) -----------------------------------------------------------------------------

// A cloner value from typed text: Mode, then the parameters (clonerParamSpecs). Geometry values take "#id" (`doc` given) or
// "None"; Mask, Field, VariantField take a field object. False with `why` for an unknown name or a value that does not fit.
bool setClonerParam(ClonerDef& d, const std::string& name, const std::string& value, const Document* doc, std::string& why);
bool setEffectorParam(Effector& e, const std::string& name, const std::string& value, const Document* doc, std::string& why);
// An effector by id ("e2"), index ("1"), or a kind only one effector has; -1 when none.
int effectorIndex(const ClonerDef& d, const std::string& idOrIndex);

// ---- working it out (the document object and the nodes both) --------------------------------------------------------------

// The clones: laid out by the mode, variants chosen, then every enabled effector in order. `variantBoxes`: each source's
// box with its anchor at the origin (one per source; no sources, no clones). Problems (a missing curve, a field param that
// is no field ...) are added to `problems`.
std::vector<Clone> computeClones(const ClonerDef& d, const std::vector<ON_BoundingBox>& variantBoxes, std::vector<std::string>* problems = nullptr);
// One effector applied to the clones (computeClones calls it for each; exposed for tests).
void applyEffector(const Effector& e, std::vector<Clone>& clones, const std::vector<ON_BoundingBox>& variantBoxes, std::vector<std::string>* problems = nullptr);
// The anchor of a source's geometry (its box's middle; a block instance's from its block in `doc`).
ON_3dPoint sourceAnchor(const ON_Geometry& g, const Document* doc = nullptr);
ON_BoundingBox sourceBox(const ON_Geometry& g, const Document* doc = nullptr);

// ---- the object ---------------------------------------------------------------------------------------------------------------

// The cloner an object's geometry carries (null: it is no cloner).
std::shared_ptr<const ClonerDef> clonerOf(const ON_Geometry& g);
bool isCloner(const ON_Geometry& g);
bool isCloner(const Object& o);
// The cloner's clones (worked out when not kept yet).
std::shared_ptr<const std::vector<Clone>> clonesOf(const Document& doc, const Object& o);
// A new cloner object of `sources` (objects; at least one), part of the open undo step: 0 with `why` when it could not be
// made. `hideSources`: the sources hidden. `reference`: the cloner's sources are new 62B reference copies of them (hidden),
// so the clones follow the originals' bases and shared layers.
ObjectId addCloner(Document& doc, ClonerDef def, const std::vector<ObjectId>& sources, bool hideSources, bool reference, std::string* why = nullptr,
                   const std::string& name = "Cloner");
// The cloner given a new definition and worked out again (its variant blocks made again where a source changed, its
// container block, its instance), as one change of the open undo step. With `live` (dragging a value), nothing is
// recorded: the blocks and the instance are swapped in (only outside an undo step).
bool setCloner(Document& doc, ObjectId id, const ClonerDef& def, std::string* why = nullptr, std::vector<std::string>* problems = nullptr, bool live = false);
// Called by Document::replace and setObjectModifiers after an object's geometry changed: a cloner moved, turned or scaled is
// laid out again where it now is; a cloner whose source, field, curve, surface or object changed follows.
void clonerAfterReplace(Document& doc, ObjectId id);
// The cloners that use the object (as a source, a field, a curve ...), by id.
std::vector<ObjectId> clonersUsing(const Document& doc, ObjectId id);
// Bake: the clones made plain block instances of the variant blocks (`asObjects` false) or plain objects (true), on the
// cloner's layer, coloured as the clones are; the cloner is taken away. The new objects (empty with `why` when refused).
std::vector<ObjectId> bakeCloner(Document& doc, ObjectId id, bool asObjects, std::string* why = nullptr);

// ---- card 62C: numbers on a cloner (Modifiers.cpp's stackNumber / setStackNumber call these for a cloner) -----------------
// "Count", "cloner.Count" (the cloner's own) or "e1.ScaleTo" (an effector's): its number (a Bool as 1 / 0).
std::optional<double> clonerNumber(const Object& o, const std::string& path, std::string* why = nullptr);
bool setClonerNumber(Document& doc, ObjectId id, const std::string& path, double value, std::string* why = nullptr);

// ---- the 3dm file and words -----------------------------------------------------------------------------------------------------

bool writeCloner(ON_BinaryArchive& a, const ClonerDef& d);
std::shared_ptr<ClonerDef> readCloner(ON_BinaryArchive& a);
// A clone in words for get_object: {index, at, scale, turn: [axis, degrees], variant (1-based), visible, colour}.
Info cloneInfo(const Clone& c);
// The cloner as get_object gives it: mode, values, sources, effectors (as modifier layers), and the clones (each listed up
// to `listUpTo`; more are summed up: how many shown and hidden, per variant, the range of sizes, the first and last few).
Info clonerInfo(const Document& doc, const Object& o, int listUpTo = 60);
// The effectors as modifiers op=list gives a stack ({base: "...", layers: [{index, id, type, on, params, mask}]}).
Info effectorsInfo(const Document& doc, const Object& o);
// Every mode and effector kind with its values (cloners op=modes, modifiers op=types on a cloner).
Info clonerKindsInfo();
// The cloner's values in one line ("Grid CountX=8 CountY=1 ...": its mode's own).
std::string clonerText(const ClonerDef& d);
std::string effectorText(const Effector& e, const Document* doc = nullptr);  // doc: geometry values as #id (62F)

}  // namespace dn
