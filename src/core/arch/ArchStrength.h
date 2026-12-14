// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65F (docs/commands/batch65_arch_style_quality.md "65F"): a style used at less than full strength, the
// representative works a style lists, and a style composed as the style window composes it (a style, a second one mixed
// in by a weight, a work, a strength). Strength is generic: at 100 % the style is as written; lower, its numbers move
// toward Building Rules' plain values (a 1.2 m cornice at 50 % is 0.6 m) and fewer of its features apply (its components
// in the order written, its mass operations, its switches and its building moves, the most telling first). Other layers
// join through a hook (card 65B's moves: addStrengthHook). Plain C++, no Qt.

#include <functional>
#include <string>
#include <vector>

#include "core/arch/ArchStyle.h"

namespace dn::arch::style {

// The style at `strength` (0 to 1; 1 or more: as it is). Writes "_strength" (the share) into it; the name stays.
Json atStrength(const Json& style, double strength);
// A layer's own way to weaken (65B's moves: drop the moves past the share): called by atStrength after the rest, in
// the order added. Kept for the program's life.
using StrengthHook = std::function<void(Json& style, double strength)>;
void addStrengthHook(const std::string& name, StrengthHook hook);
// How many of the style's features apply at this strength (a list of n: the first round(n * strength), at least one
// while strength > 0).
size_t featuresAt(size_t n, double strength);

// A style's representative works (about.works[].name), as written; empty when it lists none.
std::vector<std::string> worksOf(const Json& style);
// The same for a style by id or name (empty when there is none).
std::vector<std::string> worksOf(const std::string& nameOrId);

// What the style window composes: a style, mixed with a second one (`with`, weight 0 to 1 of it), a work laid over,
// at a strength. False with why when a name is wrong. `tuned` (when given) says whether anything differs from the style
// as it is.
struct Composed {
    std::string style, with, work;
    double weight = 0;     // of `with`
    double strength = 1;
};
bool compose(const Composed& c, Json& out, std::string& why, bool* tuned = nullptr);
// The same as ArchStyle options: "Style=x Mix=y:0.3 Work=A_Work Strength=70" (Work's spaces as _); empty fields left out.
std::string composedOptions(const Composed& c);
// A style kept as the user's own: the composed style with a new id (lower-case words with dashes, made from `name`
// when empty) and name, its parent chain and notes taken out. False with why when it cannot be one.
bool asOwnStyle(const Json& composed, const std::string& name, Json& out, std::string& why);

}  // namespace dn::arch::style
