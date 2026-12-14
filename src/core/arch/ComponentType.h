// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 50A (docs/commands/components.md, docs/commands/batch50_components.md): component types. A type ("Window
// through a wall", "Door (architecture object)", "Curtain wall (facade)", "Spiral stair" ...) is data: its kind, its
// names, its type parameters with defaults (lengths written in millimetres, used in the model's units), which of them an
// instance may set for itself, and its recipe: which of DNURBS's own modelling functions makes it and what each of that
// builder's arguments is. The library is data/arch_components/<id>.json (the format: schema.json), built in as text.
//
// The three old door and window definitions read their parameters from these types: Sketch's commands (their option
// defaults and what they build, core/commands/Sketch1001BuildCommands.cpp), 35A's door and window objects (an instance
// keeps "type" and its own width, height, sill, swing; core/arch/ArchObject*.cpp) and 45C's facade openings
// (core/arch/BuildingRules.cpp). Each makes exactly the geometry it made before (tests/test_components_50a.cpp).
//
// A document keeps its own types as document text "DNURBS.ComponentType.<id>" (an edited library type keeps the
// library's id and stands in for it in that document; a duplicate has an id of its own). The 3dm file saves them,
// and the library types the document's objects use, so the file opens elsewhere as it was (core/File3dm.cpp).
// Plain C++, no Qt.

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/nodes/Json.h"

class ONX_Model;

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::component {

using Json = dn::json::Value;

inline constexpr const char* kTextPrefix = "DNURBS.ComponentType.";

// The format (data/arch_components/schema.json).
const Json& schema();
// The kinds a type may be (window, door, opening, frame, louvre, grille, screen, stair).
std::vector<std::string> kinds();
// The builders (schema "builders"): name -> {what, args}.
std::vector<std::string> builders();

// What is wrong with a type as written, each naming the field and what may go there; empty when it is right.
std::vector<std::string> validate(const Json& type);

enum class ParamKind { Length, Number, Integer, Angle, Choice, Boolean };
const char* paramKindName(ParamKind k);

struct Param {
    std::string key;
    ParamKind kind = ParamKind::Number;
    double def = 0;      // a length in millimetres; a boolean 0 / 1; a choice its index
    std::vector<std::string> choices;
    bool hasMin = false, hasMax = false;
    double min = 0, max = 0;
    std::string what, whatZh;
    std::string choiceText() const { return kind == ParamKind::Choice && def >= 0 && size_t(def) < choices.size() ? choices[size_t(def)] : std::string(); }
};

// A recipe argument: a type parameter ("$key") or a fixed value.
struct Arg {
    std::string name;
    std::string param;  // the parameter's key, or empty for a fixed value
    Json fixed;
};

struct Type {
    std::string id, kind, name, nameZh, describe, describeZh;
    std::vector<Param> params;
    std::vector<std::string> instance;
    std::string builder;
    std::vector<Arg> args;
    std::string origin;          // "" (the library's own), "library" (saved with a document as it was), "document"
    std::string duplicatedFrom;
    std::string family;                // card 49B: a style component's family (classical, chinese ...); empty for 50A's
    std::vector<std::string> aliases;  // card 49B: other names a style's elements.list may give it
    Json json;                   // as written
    const Param* param(const std::string& key) const;
    bool overridable(const std::string& key) const;
    const Arg* arg(const std::string& name) const;
};
using TypePtr = std::shared_ptr<const Type>;

// A type from JSON, checked (false with every mistake in `why`, one per line).
bool read(const Json& json, Type& out, std::string& why);

// The library: ids in kind then name order; a type (null when there is none); a type as written; mistakes found in the
// library's own files (empty when every file is right).
std::vector<std::string> libraryIds();
TypePtr library(const std::string& id);
std::string libraryText(const std::string& id);
const std::vector<std::string>& libraryErrors();

// A type for a document: its own (edited or duplicated) one, else the library's; null when neither has it (or the
// document's text is broken: `why`). `doc` may be null (the library only).
TypePtr find(const Document* doc, const std::string& id, std::string* why = nullptr);
bool inDocument(const Document& doc, const std::string& id);
std::vector<std::string> documentIds(const Document& doc);
// Every id a document can use: the library's and its own, sorted (kind, then id).
std::vector<std::string> allIds(const Document* doc);

// ---- values. Lengths in the model's units; booleans 0 / 1; choices by their word (and index).
struct Values {
    std::map<std::string, double> num;
    std::map<std::string, std::string> text;
    double get(const std::string& k, double fallback = 0) const;
    std::string str(const std::string& k, const std::string& fallback = {}) const;
    bool flag(const std::string& k, bool fallback = false) const { return get(k, fallback ? 1 : 0) != 0; }
    bool has(const std::string& k) const { return num.count(k) || text.count(k); }
};
// How millimetres become model units (Sketch: mm * units per mm; 35A: dn::arch::mm; 45C: mm / 1000 * units per metre).
using FromMm = std::function<double(double mm)>;
FromMm unitsPerMm(double perMm);
// The type's parameters at their defaults.
Values defaults(const Type& t, const FromMm& fromMm);
// The recipe's arguments (builder argument -> value), from the parameter values; fixed lengths turned by fromMm.
Values arguments(const Type& t, const Values& params, const FromMm& fromMm);
// An argument's choice as its index in the builder's list of choices (-1 when it is none of them).
int argChoice(const Type& t, const Values& args, const std::string& arg);

// ---- changing a document's types. Each is one undoable change of the document text (part of the open undo step, or
// its own named `step`). False with `why` when refused (nothing changed).
// A type kept in the document (checked first).
bool store(Document& doc, const Type& t, const std::string& step, std::string* why = nullptr);
// Parameters' defaults, names or description changed: (key, typed text). Lengths typed in the model's units (`perMm`:
// model units per millimetre); a choice by its word (any case, a prefix will do); yes / no; name=, name_zh=, describe=.
// `said`: each change, "frame_width: 50 -> 70 mm".
bool edit(Document& doc, const std::string& id, const std::vector<std::pair<std::string, std::string>>& changes, double perMm,
          const std::string& step, std::string* why = nullptr, std::vector<std::string>* said = nullptr);
// A copy under a new id (lower case words with -), named `name` ("" : the old name + " (copy)").
bool duplicate(Document& doc, const std::string& id, const std::string& newId, const std::string& name, const std::string& step,
               std::string* why = nullptr);
// The document's own copy dropped (a library type is the library's again; a duplicate is gone).
bool reset(Document& doc, const std::string& id, const std::string& step, std::string* why = nullptr);

// The objects of a document using a type (35A doors and windows: their "type", or the kind's default type; card 50D:
// placed components too).
std::vector<ObjectId> users(const Document& doc, const std::string& id);
// The type a 35A door or window uses by default.
const char* defaultArchType(bool door);

// ---- the 3dm file: the document's types and the library types its objects use, as document user strings.
void writeTypes(const Document& doc, ONX_Model& model);
void readTypes(Document& doc, const ONX_Model& model);

// ---- text
// The type's every parameter (defaults in the model's units when `perMm` > 0, with the millimetres), the recipe, where
// it is (library / document), and how many objects use it in `doc`.
std::string describe(const Type& t, const Document* doc, double perMm = 0, const std::string& unitName = {});
std::string oneLine(const Type& t);
// Ids made of lower case letters, digits and - (not starting or ending with -).
bool usableId(const std::string& id);

}  // namespace dn::component
