// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59E-1 (docs/commands/batch59_curved_architecture.md): one rule for commands whose curves play different parts
// (a rail or a path, and cross-sections). What a command works on comes from the selection when there is one (Move's
// objects, ExtrudeCrv's curves, Pipe's paths, Loft's sections, ArrayCrv's objects). A part that the selection could
// as well not be (Sweep1's rail, SubDSweep1's and SubDSweep2's paths: a curve just drawn is more often the
// cross-section) is filled from the selection only when it was chosen (select, a click, a box), never from what the
// last command left selected: that part is asked for at its prompt, and the curve stays selected for the next one.

#include <algorithm>

#include "core/Document.h"

namespace dn {

// Whether `id` is selected only because the last command that changed objects made or changed it and left it selected
// (nothing selected or deselected anything since).
inline bool leftSelectedByLastCommand(const Document& doc, ObjectId id)
{
    if (!doc.selectionLeftByLastCommand()) return false;
    const auto& last = doc.lastResult();
    return std::find(last.begin(), last.end(), id) != last.end();
}

}  // namespace dn
