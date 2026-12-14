// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39L (docs/commands/batch39_plan.md): a model's parts and how they sit together, for AI clients. A plan's
// structure level says what the thing is, its parts (name, role, how many, seen or inferred and on what basis) and the
// relations between them in a fixed vocabulary (symmetric, array, on, attached, inside, aligned, same_size). It is kept
// with the model (document text DNURBS.Structure); each object says which part it is (its user text DNURBS.Part, else
// its name), and that follows the object through booleans and DeleteInput (Document::stampStep). The relations are
// checked on the objects' boxes: what fails and by how much, and which objects.
//
// No templates or recipes of any kind of object: the structure is what the client writes.

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/nodes/Json.h"

namespace dn {

struct Object;

struct StructPart {
    std::string name, role;
    int count = 1;
    bool inferred = false;  // else seen (or given)
    std::string basis;      // why, for an inferred part
    bool ask = false;       // ask the user about it first
    json::Value objects;    // the client's own list of its objects (ids, "$name"), or null
};

struct StructRelation {
    std::string type;  // one of relationTypes()
    json::Value spec;  // the whole entry as given
    std::vector<std::string> parts;  // the parts it names, in order (the first is the subject)
};

// Card 39X: the whole's default mirror plane, said first with the kind; the generic structure of the kind is symmetric
// unless the image clearly shows otherwise (plane none with its basis).
struct StructSymmetry {
    bool given = false;
    int axis = -1;  // 0 x (mirrored across the YZ plane), 1 y, 2 z; -1 none
    bool hasAt = false;
    double at = 0;      // the plane's place on its axis (left out: the middle of the structure's objects)
    std::string basis;  // why: required for none
};

// Card 39X (the user's addition): how the whole is formed, chosen after the structure: an approach (a method family:
// SubD box modeling, NURBS parts joined, pipes along a skeleton, solid cutting, revolve / extrude profiles), why, and
// 3 to 6 big steps in order. The user's own strategy (from chat, a sketch or a markup note) is marked source "user" and
// is taken as given: the client only fills in the numbers.
struct StructStrategy {
    bool given = false;
    std::string approach, why;
    std::string source = "ai";  // "ai" or "user"
    std::vector<std::string> steps;
};

struct PartStructure {
    std::string kind;  // card 39X: what kind of thing it is ("armchair", "table lamp", "a stool with a shelf")
    StructSymmetry symmetry;
    StructStrategy strategy;
    std::string what;
    std::vector<StructPart> parts;
    std::vector<StructRelation> relations;
    const StructPart* part(const std::string& name) const;  // any case
};

const std::vector<std::string>& relationTypes();

// Reads {what, parts: [...], relations: [...]} (a plan step's fields; level and name are let through). Nothing, with
// `why`, when anything is missing or unknown: a part without a name, two parts of one name, an inferred part without
// its basis, a relation of another type or naming a part not listed, an unknown key.
std::optional<PartStructure> readPartStructure(const json::Value& v, std::string* why);
// Card 39X: what a structure a plan gives must say beside its parts: its kind and its symmetry. Empty when both are
// there, else a sentence for the AI client with the shortest right example. (A structure kept by an earlier version
// without them still reads.)
std::string partStructureLacks(const PartStructure& s);
// Card 39X: the strategy as numbered lines for the head of plan's answer ("strategy (from the AI): SubD box modeling: why",
// "  1. ...", ...); empty when there is none.
// Card BASE-D: one line suggesting "base surface + detail layer" for a curved, organic, product or vehicle kind whose strategy
// is something else; empty otherwise.
std::string baseSurfaceHint(const PartStructure& s);
std::vector<std::string> strategyLines(const StructStrategy& s);
json::Value partStructureJson(const PartStructure& s);
// One line a part and a relation, for answers.
std::vector<std::string> partStructureLines(const PartStructure& s);
std::string relationWords(const StructRelation& r);
// What changed from `before` to `after`: parts added, dropped, their count or seen / inferred; relations added, dropped.
std::vector<std::string> partStructureChanges(const PartStructure& before, const PartStructure& after);

// ---- objects and parts
inline constexpr const char* kStructureKey = "DNURBS.Structure";  // the document text
inline constexpr const char* kPartKey = "DNURBS.Part";            // an object's user text: its part(s), "leg" or "leg; top"
std::vector<std::string> partsOfObject(const Object& o);
std::vector<std::pair<std::string, std::string>> withObjectParts(std::vector<std::pair<std::string, std::string>> strings,
                                                                 const std::vector<std::string>& parts);
// The part an object of this name is (the name itself, or the name and a number or words after it: "leg 2", "leg_fl";
// the longest part name that fits), else empty.
std::string partForName(const PartStructure& s, const std::string& objectName);

// ---- the check, on the objects' boxes
struct PartBox {
    long long id = 0;
    double min[3] = {0, 0, 0}, max[3] = {0, 0, 0};
};
using PartObjects = std::map<std::string, std::vector<PartBox>>;  // by part name as the structure has it

struct StructureCheck {
    int relations = 0, failing = 0, countsOff = 0;
    double tol = 0;
    std::vector<std::string> fails;  // relations that do not hold: what, by how much, which objects
    std::vector<std::string> holds;
    std::vector<std::string> counts;  // parts with another number of objects than they say
    // "structure check: 5 relations, 2 do not hold (symmetric ...: off 15; ...); part 'leg' has 3 objects of 4".
    std::string summary() const;
};
StructureCheck checkPartStructure(const PartStructure& s, const PartObjects& objects, double tol);

}  // namespace dn
