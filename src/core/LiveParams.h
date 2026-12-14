// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 62C (docs/commands/batch62_live_modeling.md, "62C 活的参数关系"): live relations between values and between
// objects, kept in the document. Only the public ideas of parameter wiring, drivers and constraints as 3ds Max, Maya and
// C4D document them (named parameters, expressions, driven keys, mate / aim / parent constraints); names, behaviour and
// code are our own.
//
// - Named parameters: the document holds numbers with names (层高 = 3.6, 柱距 = 8.4). One is a plain value, an
//   expression of others (柱高 = 层高 * 3; the Expression node's language, nodes/Expression.h, which card 43B's code
//   compiles too: no new parser), or driven by another through a mapping curve (a few points, straight between them:
//   开合 0..1 drives 门角 0..90). A cycle is refused, naming the parameters in it.
// - Links bind an expression of the parameters to something that has a number:
//     modifier   a modifier layer's number on an object ("m2.Degrees", core/Modifiers.h's setStackNumber)
//     history    a construction-history value of an object (what set_history_value changes: "distance")
//     slider     a named slider (or number) of the document's node graph
//     transform  an object's place: x, y, z (its pivot's world coordinate), rotate (degrees about one of its own frame's
//                axes through the pivot), scale (about the pivot); a block instance's pivot is its insertion point.
//                Card 62B's reference copies are objects with a frame like any other, so their transforms bind the same
//                way once they exist (nothing here is specific to block instances but the default pivot).
//   Changing a parameter works out every parameter after it in dependency order, then every link whose value changed;
//   construction history then makes children again and kept constraints follow (both at the end of the step), so the
//   whole change is one undo step.
// - Constraints keep a relation between two objects (A follows B): mate (a face of A on a face of B, by card 60A's
//   lasting names), coaxial (a cylindrical face of A on the axis of one of B), aim (an axis of A's frame toward a point
//   or an object), follow (A moves with B's frame). They are enforced at the end of every undo step (History's step-end
//   hooks): B moved, pushed or turned, A follows. A relation that cannot hold (a face gone, a face no longer planar, an
//   object deleted) leaves A where it is, and the reason is kept and said.
//
// Kept as the document text DNURBS.LiveParams (JSON; undoable with changeDocumentText; saved in the 3dm file as a
// document user string, as card 51C's design options are). Objects are named by their lasting ids (ON_UUID). A file
// without it opens as before.
//
// No Qt. Answers in English (for the AI client).

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/ObjectInfo.h"

namespace dn {

class Document;
struct Object;
using ObjectId = std::uint64_t;

namespace live {

constexpr const char* kTextKey = "DNURBS.LiveParams";

struct Param {
    std::string name;
    double value = 0;               // its value (worked out, for one with an expression or a driver)
    std::string expr;               // an expression of other parameters; empty: a plain value
    std::string from;               // driven: the parameter driving it ...
    std::vector<ON_2dPoint> curve;  // ... through these points (x the driver's value, y this one's), by x; straight between
    std::string note;
};

enum class TargetKind { Modifier, History, Slider, Transform };
struct Target {
    TargetKind kind = TargetKind::Modifier;
    ON_UUID object = ON_nil_uuid;           // not for a slider
    std::string key;                        // "m2.Degrees" / a history value's key / a slider's name / x y z rotate scale
    int axis = 2;                           // transform rotate: the object's own frame axis (0 x, 1 y, 2 z)
    ON_3dPoint pivot = ON_3dPoint::Origin;  // transform: the pivot in the object's frame coordinates (moves with it)
    double last = 0;                        // transform rotate / scale: the value its place stands for now
};
struct Link {
    std::string id;  // L1, L2 ...
    Target target;
    std::string expr;
};

enum class ConstraintKind { Mate, Coaxial, Aim, Follow };
struct Constraint {
    std::string id;  // C1, C2 ...
    ConstraintKind kind = ConstraintKind::Follow;
    ON_UUID a = ON_nil_uuid, b = ON_nil_uuid;      // A follows B (aim: B may be nil, with `point`)
    std::string faceA, faceB;                      // mate, coaxial: by their lasting names
    ON_3dPoint point = ON_3dPoint::UnsetPoint;     // aim at a point
    int axis = 0;                                  // aim: A's frame axis that points (0 x, 1 y, 2 z)
    ON_Plane bFrame = ON_Plane::World_xy;          // B's frame when last enforced (A moves by its motion since)
};

struct Set {
    std::vector<Param> params;
    std::vector<Link> links;
    std::vector<Constraint> constraints;
    int nextLink = 1, nextConstraint = 1;
    const Param* find(const std::string& name) const;
    Param* find(const std::string& name);
    bool empty() const { return params.empty() && links.empty() && constraints.empty(); }
};

// ---- the document text ------------------------------------------------------------------------------------------------
Set read(const Document& doc);
std::string write(const Set& s);
// Kept in the document as one change of the open undo step (else a step of its own named `step`).
void store(Document& doc, const Set& s, const std::string& step = "Parameters");

const char* targetKindName(TargetKind k);
const char* constraintKindName(ConstraintKind k);
std::optional<ConstraintKind> constraintKindNamed(const std::string& name);  // mate (contact), coaxial, aim, follow

// ---- values -----------------------------------------------------------------------------------------------------------

// The driven value at `x` (straight between the points, flat past the ends).
double curveValue(const std::vector<ON_2dPoint>& curve, double x);

struct Evaluated {
    bool ok = false;
    std::string error;                     // a cycle ("cycle: 柱高 -> 层高 -> 柱高"), an unknown name, an unreadable expression
    std::vector<std::string> cycle;        // the parameters in a cycle, in order
    std::map<std::string, double> values;  // every parameter's value
    std::vector<std::string> order;        // dependency order (each after those it reads)
};
Evaluated evaluate(const Set& s);
// The parameters an expression reads that are parameters of `s` (and the unknown ones in `unknown`).
std::vector<std::string> namesRead(const Set& s, const std::string& expr, std::vector<std::string>* unknown = nullptr);

// ---- changes (each one undo step of its own unless one is open; nothing changed when refused) --------------------------

struct Report {
    std::vector<ObjectId> changed;      // objects whose geometry changed in the step (links, history, constraints)
    std::vector<std::string> notes;     // "层高 = 4", "L3: object 12 z = 4.9" ...
    std::vector<std::string> problems;  // links that could not be applied, constraints that stopped
};

// A parameter added or given again: a value (`p.expr` and `p.from` empty), an expression, or a driver (`from` and `curve`).
bool define(Document& doc, const Param& p, std::string* why, Report* report = nullptr);
// Plain parameters given new values, all at once.
bool setValues(Document& doc, const std::vector<std::pair<std::string, double>>& values, std::string* why, Report* report = nullptr);
// `name` driven by `from` through `curve` (at least two points); `name` is made when there is none.
bool drive(Document& doc, const std::string& name, const std::string& from, std::vector<ON_2dPoint> curve, std::string* why,
           Report* report = nullptr);
// A parameter taken away (refused while another parameter or a link reads it).
bool removeParam(Document& doc, const std::string& name, std::string* why);
// A link added (or, with the same target as one there, given a new expression) and applied at once. A transform's
// `pivot` is given in world coordinates here (nullopt: an instance's insertion point, else the object's lowest box
// corner); `at` is the value its place stands for now (rotate: default 0, scale: default 1).
bool link(Document& doc, ObjectId object, Target target, const std::string& expr, std::string* why, Report* report = nullptr,
          std::optional<ON_3dPoint> pivotWorld = std::nullopt, std::optional<double> at = std::nullopt);
// Links taken off: by id ("L3"), or every link on the object (and key when not empty).
int unlink(Document& doc, const std::string& linkId, ObjectId object, const std::string& key, std::string* why);
// Every link applied again (after an undo, a file read): the number changed.
int applyAll(Document& doc, Report* report = nullptr);
// Card 77J (62C): only the node graph's sliders set to what their links give now (no model step); run after every undo
// and redo, so a parameter step undone puts its sliders back at once. How many changed.
int syncSliders(Document& doc);

// A link's target value now (nothing with `why` when its object, layer or value is gone).
std::optional<double> targetValue(const Document& doc, const Target& t, std::string* why = nullptr);

// The objects a parameter changes: through links (directly or through the parameters reading it), the children their
// construction history makes again, and the objects kept following them.
std::vector<ObjectId> affects(const Document& doc, const Set& s, const std::string& name);

// The node graph's sliders: read and set by name. The default works on the document's graph text; the window puts its
// own (its open editor's graph, worked out again).
using SliderGet = std::function<std::optional<double>(const Document&, const std::string& name)>;
using SliderSet = std::function<bool(Document&, const std::string& name, double value, std::string& why)>;
void setSliderHooks(SliderGet get, SliderSet set);
std::optional<double> sliderValueInGraph(const std::string& graphJson, const std::string& name);
bool setSliderInDocument(Document& doc, const std::string& name, double value, std::string& why);

// ---- constraints ------------------------------------------------------------------------------------------------------

// Kept from now on (checked to hold first: a relation that cannot be met now is refused, with why). Refused when it would
// close a loop of objects following each other.
bool keep(Document& doc, Constraint c, std::string* why, std::string* id = nullptr);
// "keep this": the relation relations() reads between A and B made a constraint: `relation` "contact" (a planar contact:
// mate), "coaxial", "follow" or empty (the first contact, else the first coaxial pair, else follow); `index` picks among
// several.
bool keepRelation(Document& doc, ObjectId a, ObjectId b, const std::string& relation, int index, std::string* why, std::string* id = nullptr);
// Taken off: by id, or every constraint on `a` (as A or B).
int release(Document& doc, const std::string& id, ObjectId a, std::string* why);
// Enforced (the step-end hook does this at the end of every step; tests call it too): each constraint, in order of what
// follows what, moves its A; one that cannot hold leaves A and says why. The ids moved.
std::vector<ObjectId> enforce(Document& doc);
// Why a constraint is stopped now (empty: it holds).
std::string constraintStatus(const Document& doc, const Constraint& c);

// ---- card 51C: between two design options (MorphBlend) ------------------------------------------------------------------
// The object at the same place (document order) in option `groupOption` ("Tower mass/B") as `id` has in its own option of
// that group; 0 with `why` when it is in no option of the group or the other option has no object there.
ObjectId optionCounterpart(const Document& doc, ObjectId id, const std::string& groupOption, std::string* why);
// "30 % between option A and option B": every object of option `from` given a MorphBlend layer (or its MorphBlend layer
// toward `to` changed) toward its counterpart in `to`, at `weight`; one undo step. The objects changed; empty with `why`
// when the options differ in count or an object's topology does not match its counterpart's (nothing changed then).
std::vector<ObjectId> blendOptions(Document& doc, const std::string& group, const std::string& from, const std::string& to, double weight,
                                   std::string* why);

// ---- answers (params op=list, relations op=list_kept) -------------------------------------------------------------------
Info paramsInfo(const Document& doc);
Info constraintsInfo(const Document& doc);
// A link's target in words: "object 12 m2.Degrees", "slider Floors", "object 7 z (pivot ...)".
std::string targetWords(const Document& doc, const Target& t);

}  // namespace live
}  // namespace dn
