// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66D (docs/commands/batch66_jewelry_language.md, "66D"): the jewelry style library: card 66A's entries (its ten
// types and ten styles, data/jewelry_styles/*.json, the blind baseline's seed) with the periods, regional traditions and
// designers this card adds over them (data/jewelry_styles/library/*.json, the same format; a designer is a child of its
// period's entry, a regional craft of its general craft). One dn::style::Library holds them all: it is the one registered
// as kind "jewelry" (describe_style, find_styles, check style_fit kind=jewelry), the one the Jewelry window lists, the one
// JewelryStyle builds from and the one the ready-made previews cover. Card 66A's library() stays the seed alone (its
// four blind groups of five), so its baseline can be measured again the same way.
// Plain C++, no Qt.

#include <string>
#include <vector>

#include "core/FormStyle.h"

namespace dn::jewelry {

// The whole library: card 66A's entries and this card's.
const dn::style::Library& styleLibrary();
// Its ids (card 66A's and this card's), in id order.
std::vector<std::string> styleIds();
// Whether an id is one of card 66A's seed entries (data/jewelry_styles/*.json) rather than this card's.
bool isSeedEntry(const std::string& id);
// The catalogue's groups (about.group) in the window's order: the types, then the styles from the periods to the
// present, the designers, the crafts and the regions; and the members of one, in id order.
std::vector<std::string> styleGroups();
std::vector<std::string> styleGroupMembers(const std::string& group);

}  // namespace dn::jewelry
