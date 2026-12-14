// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Matching what is typed on the command line against command (or option) names, best first: the whole name, then
// names it begins, then the capitals of a name (bs: BooleanSplit, acos: ArrayCrvOnSrf), then a word inside a name it
// begins (split: BooleanSplit), then anywhere inside. Names used more often come first among equals, then shorter.

#include <map>
#include <string>
#include <vector>

namespace dn {

// `uses`: how often each name was used lately (by name, any case). At most `max` names.
std::vector<std::string> matchNames(const std::string& typed, const std::vector<std::string>& names,
                                    const std::map<std::string, int>& uses = {}, std::size_t max = 12);

// Whether `typed` is the start of `name`, ignoring case (then it can be completed in place).
bool beginsName(const std::string& typed, const std::string& name);

}  // namespace dn
