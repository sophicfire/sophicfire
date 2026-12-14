// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 48C (docs/commands/grammar.md): a grammar's derivation kept in a document. Its lines (the axiom's outlines and
// every application's cuts and circles) are curve objects on Grammar::Lines, exact lines and arcs, tagged
// "DNURBS.Grammar" = "<name>|<key>"; the bars round the pieces (card 47C/47D's trimmed bars, with a Frame cut along the
// axiom's outline when the grammar asks for one) are one object on Grammar::Bars, flat or extruded. The derivation
// (grammar, parameters, seed, the ordered list of applications, the plane, the output) is the user text
// "DNURBS.Grammar.state" on the first of its objects, so it is saved in the 3dm file and taken back with undo. Making
// it again replaces the objects in place (same ids), adds and removes the difference, in one undo step.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/Grammar.h"

namespace dn {
class Document;
using ObjectId = std::uint64_t;
}  // namespace dn

namespace dn::grammar {

inline constexpr const char* kObjectKey = "DNURBS.Grammar";       // "<name>|<key>": a0.1, s4.0, bars
inline constexpr const char* kStateKey = "DNURBS.Grammar.state";  // on the first object: the derivation (JSON)

struct Output {
    double bar = -1;    // bar width (-1: the grammar's output.bars; 0: lines only)
    double frame = -1;  // frame width (-1: the grammar's output.frame)
    double depth = 0;   // extruded (0: flat)
    int layers = 1;
};

struct DocDerivation {
    std::string name;
    State state;
    ON_Plane plane = ON_xy_plane;
    Output out;
};

std::vector<std::string> derivationNames(const Document& doc);
std::string nextDerivationName(const Document& doc, const std::string& base = "Grammar");
std::optional<DocDerivation> loadDerivation(const Document& doc, const std::string& name, std::string* why = nullptr);
std::vector<std::pair<ObjectId, std::string>> derivationObjects(const Document& doc, const std::string& name);
// The derivation an object belongs to (empty when none).
std::string derivationOf(const Document& doc, ObjectId id);

// The bar and frame widths the output asks for (the grammar's own when -1).
double barWidth(const DocDerivation& d);
double frameWidth(const DocDerivation& d);

struct Applied {
    bool ok = false;
    std::vector<ObjectId> objects;  // lines, then the bars
    ObjectId bars = 0;
    int added = 0, replaced = 0, removed = 0;
    int pieces = 0, openings = 0;
    std::string summary, why;
};
// Made (or made again) in one undo step `step` (or the open one).
Applied applyDerivation(Document& doc, const DocDerivation& d, const std::string& step);
bool deleteDerivation(Document& doc, const std::string& name, const std::string& step);

json::Value derivationJson(const DocDerivation& d, bool shapes);
std::optional<DocDerivation> derivationFromJson(const json::Value& v, std::string* why = nullptr);

// A grammar from a name (the library) or from JSON text / a .json file path.
std::optional<Grammar> resolveGrammar(const std::string& nameOrJson, std::string* why = nullptr);
// "size:90,W:600" (or "size=90 W=600") into parameter overrides; false with `why` when it does not read.
bool readParams(const std::string& text, std::map<std::string, std::string>& out, std::string* why = nullptr);

// The ice-ray grammar on a closed polygon (in the plane's coordinates) instead of its rectangle.
Grammar iceRayOn(const std::vector<Vec2>& polygon);

// run_code's dn.grammar (docs/commands/grammar.md): grammars, grammar, ops, check, derive (no document), list, get,
// svg, replay; writing: start, step, run, undo, rule, set, delete. JSON in, JSON out ({error} when it fails).
json::Value scriptCall(Document& doc, const std::string& op, const json::Value& args);
bool scriptWrites(const std::string& op);

}  // namespace dn::grammar
