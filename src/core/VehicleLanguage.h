// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67D (docs/commands/batch67_vehicles.md "67D"): the vehicle form languages.
//   - The library: data/vehicles/languages/*.json in the categories' format and library (kind=vehicle; about.family
//     "language"): by period and region (streamline, tailfin, wedge, biodesign, hard-edge, electric minimalism, Italian
//     coachbuilding, German functionalism, Japanese, American muscle; aircraft and boat periods). Each has principles in
//     our own words, the categories it applies to and is tested on, its signature moves, 3-5 criteria and how it differs
//     from its close relatives; designers are references only (their publicly stated principles), no vehicle anywhere.
//   - The signature moves (about forty: wedge, coke-bottle waist, floating roof, cab-forward, tumblehome, fastback, Kamm
//     tail, long hood, one box, flares, haunches, tailfins, chrome strakes, a character line, tapered glasshouse, raked
//     windscreen ...; swept, straight and high-aspect wings, winglets; deep V, plumb or raked stems, sheer, planking) are
//     registered on card 61A's shared move executor (core/FormMoves.h) as "vehicle:<name>", the way 65B and 66C did
//     theirs. A move changes the package's numbers (the 67A package values and the 67B body's section values: Roof=,
//     Cowl=, Waist=, Facet=, Fin= ...) and the 67C parts' values (Lamp.Shape= ...), before the package and its body are
//     built, so the Vehicle command's history makes the language again when the wheelbase is dragged. Values the user gave
//     keep theirs. Each move names the measure that shows it and by how much (its own check).
//   - The measures the languages' criteria use (wedge angle, windscreen rake, waist, flares, tail face, fins, trim lines,
//     section fullness, tumblehome, glass taper, rear pillar, lamps, grille, handles, winglets, nose, stem rake, sheer
//     spring) are read off the body surfaces and the parts (languageMeasures, called by measure()), so check style_fit
//     kind=vehicle style=wedge measures a package as it is in the model.
// Plain C++, no Qt.

#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Vehicle.h"

namespace dn::vehicle {

// ---------------------------------------------------------------- the languages

// The languages' ids (in id order).
std::vector<std::string> languageIds();
// The id a name stands for (either language, an alias); empty when it names no language.
std::string languageOf(const std::string& name);
// The blind-test groups of close relatives (about.group) in a fixed order, and their members.
std::vector<std::string> languageGroups();
std::vector<std::string> languageGroupMembers(const std::string& group);
// A language's categories (language.applies) and test categories (language.test).
std::vector<std::string> languageApplies(const std::string& id);
std::vector<std::string> languageTests(const std::string& id);
// A language as text: names, period, region, principles, moves, criteria, how it differs.
std::string languageText(const std::string& id);
// Every language, one line each.
std::string languagesListText();

// ---------------------------------------------------------------- the moves

extern const char* const kMovePrefix;  // "vehicle:"

struct LanguageMove {
    std::string name, family;  // family: car, aircraft or boat
    std::string what, whatZh;
    std::string params;        // "amount 0.3-2 (1: as written)"
    // Its own check: the measure it changes, by at least `change` (signed) on `test` at amount 1.
    std::string measure;
    double change = 0;
    std::string test;
};
const std::vector<LanguageMove>& languageMoves();
const LanguageMove* languageMove(const std::string& name);
// The moves as text (Vehicle Language=moves).
std::string languageMovesText();
// The moves on the shared executor's table (once).
void ensureLanguageMoves();

// What a language did to a package's numbers.
struct LanguageRun {
    std::string id;
    std::map<std::string, double> partValues;  // the parts' values it chose ("lamp.shape" ...), under the user's
    std::set<std::string> moved;               // the package values it changed
    std::vector<std::string> steps;            // one line a move: what it did
    std::vector<std::string> notes;            // gaps, values kept because the user gave them
};
// Runs the language's moves (by name or id) on `num` (the category's numbers with its rules applied) through the shared
// executor. False, with why, when there is no such language or it does not apply to the category.
bool applyLanguage(const std::string& language, const Params& prm, const std::string& family, std::map<std::string, double>& num, LanguageRun& run,
                   std::string& why);
// A single move on the numbers (for its own check and the node): the same code the executor runs.
bool applyMove(const std::string& move, double amount, int count, const Params& prm, const std::string& family, std::map<std::string, double>& num,
               std::map<std::string, double>& partValues, std::string& why);

// ---------------------------------------------------------------- measures

// The form languages' measures on the package's body surfaces and parts, added to `out` (those that apply).
void languageMeasures(const Package& p, std::map<std::string, double>& out);

}  // namespace dn::vehicle
