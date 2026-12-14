// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65G (docs/commands/batch65_arch_style_quality.md, "65G"): an architectural style as an AI client asks for it.
//   - profile: the part of describe_style an AI models from: the signature moves in the order they run (with their
//     parameters, and where they come from when inherited), the recognition criteria (each with the moves that move its
//     measure), the type and scale, the materials and how the style differs from its close relatives;
//   - find: styles by a move ("which styles use a fine-stick lattice", move=stick_lattice), by plan type
//     (typology=courtyard) and by material (material=brick, 砖), each hit with why;
//   - remedies: for a criterion check style_fit says is missed, the moves that move its measure the right way (measured
//     on a neutral slab by tests/test_arch_styles_65g.cpp), or the style field to change when no move does.
// The loop the modeling guide teaches (get_guide topic=style_loop): pick a style, build it, check style_fit, add the
// moves it lacks one at a time (ArchMove KeepAs= Replace=, or write_style), check again. Plain C++, no Qt.

#include <string>
#include <vector>

#include "core/StyleFit.h"
#include "core/nodes/Json.h"

namespace dn::arch::lookup {

using Json = dn::json::Value;

// The move a phrase names: its id ("stick_lattice"), its words in any order ("fine-stick lattice", "a stick lattice"),
// its Chinese name ("细杆格栅") or a common other word ("louvers", "brise-soleil", "slit of light"). Empty when none.
// `rest` gets the words not taken by the move (to tell "which styles use X" from a longer query).
std::string moveIn(const std::string& phrase, std::string* rest = nullptr);
// True when the words left after the move are only asking ("which styles use", "哪些风格用了"): the query is move=.
bool onlyAsks(const std::string& rest);
// A plan type said in English or Chinese ("courtyard", "围合院落", "siheyuan", "四合院"); empty when none.
std::string planIn(const std::string& phrase);

struct Use {
    std::string id, name, nameZh;
    std::string why;   // "moves: stick_lattice (spacing 0.7 m ...)", "typology: courtyard", "materials: wall dark red brick"
    std::string from;  // where the move or type comes from when inherited (a parent's id); empty when its own
    int works = 0;     // its representative works whose own moves use the move (about.works[].overrides.moves)
};

struct Query {
    std::string move;      // a move's id or words
    std::string typology;  // a plan type, or "court" for any court (by type or by a court move)
    std::string material;  // a word in the materials' names (English or a few Chinese words: 砖 木 石 混凝土 ...)
    int limit = 40;
};
// The library's styles and the own ones that match every filter given (in id order, own before inherited). False, with
// why, when a filter names nothing (no such move or plan type: what there is).
bool find(const Query& q, std::vector<Use>& out, std::string& why);
// find_styles' answer for a query (the move, plan and material lines).
std::string findText(const Query& q, const std::vector<Use>& found);

// What moves a measure the way a missed criterion needs (raise: below its min; else above its max).
struct Remedy {
    std::string move;    // a move id, or empty when the fix is a style field
    std::string params;  // JSON without spaces for ArchMove Params= (may be empty)
    std::string field;   // the style field to change when no move does ("roof.type flat")
};
std::vector<Remedy> remedies(const std::string& measure, bool raise);
// The measures the table covers, each with its direction (for the test that checks every row on a slab).
std::vector<std::pair<std::string, bool>> remedyMeasures();
// One line for a missed criterion: "try ArchMove Move=wall_plates, or ..."; empty when it passed or nothing is known.
std::string remedyText(const dn::form::CriterionResult& c);

// describe_style's head for modelling (the style resolved: its parents laid under it).
std::string profile(const Json& style);

// Card 74I: find_styles' words as what they mean (the arch library's LibrarySpec::queryTerms). Each term is a list of
// words that say the same thing, any of which may match a style (a Chinese word and its English ones: 海边 / sea /
// seaside / coast / beach); filler words ("a", "in", "the", "的", "里", "small", "quiet" ...) and bare numbers are left
// out; a decade ("70 年代", "the 70s", "1970s") is the term "@decade:1970" (a style whose period covers it). Chinese
// without a known word is kept in pieces of two characters or more, split at its filler characters.
std::vector<std::vector<std::string>> queryTerms(const std::string& words);

}  // namespace dn::arch::lookup
