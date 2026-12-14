// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The selection filter (docs/commands/select_more.md): kinds of object clicks and boxes may take. Each kind is a
// SelectKind bit; a command's own kinds and the filter must both allow an object.

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

struct FilterKind {
    unsigned bit;
    const char* name;   // what the user types and the panel shows, e.g. "Curves"
};
// The kinds in the order the panel lists them.
const std::vector<FilterKind>& filterKinds();
// Every kind on: no filtering.
constexpr unsigned kFilterAll = SelectAnyKind;
// Whether the filter leaves anything out.
bool filterActive(unsigned filter);
// What a step may take: the command's kinds and the filter's.
inline unsigned filteredKinds(unsigned commandKinds, unsigned filter) { return commandKinds & filter; }
// "Curves, Surfaces" (the kinds on), "everything but Blocks" (when most are on), "everything", or "nothing".
std::string filterText(unsigned filter);
// For the app's settings: the names of the kinds that are off, comma separated ("" when none), and back.
std::string filterOffNames(unsigned filter);
unsigned filterFromOffNames(const std::string& names);

}  // namespace dn
