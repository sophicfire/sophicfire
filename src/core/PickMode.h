// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 77R (docs/commands/direct_pick_drag.md, docs/commands/subd_keys_modes.md): one switch for what a click picks.
// The mode is the selection filter's (subdModeOf): Object, Point, Edge, Face. Here, without the window so it can be
// tested: what the mode takes of solids, when the SubD letters (E, C, L, K ...) work, and the line a click gets that the
// mode takes nothing from.

#include <string>

#include "core/SubDModes.h"

class ON_Geometry;

namespace dn {

// What a plain click takes of solids with this selection filter: SubDPickEdges and SubDPickFaces bits (SubDPicking.h).
// 0 while any kind of object can be picked, and in Point mode (a solid's points are not picked on their own).
unsigned solidPickKinds(unsigned selectionFilter);

// The SubD letters are for the SubD being worked on: they run their command only with a SubD, its parts or its control
// points picked. With nothing picked, or only solids, curves ..., a letter is typed on the command line.
bool subdLettersApply(const Document& doc);

// What to say when a click in a pick mode landed on `g` and took nothing of it ("" in Object mode).
std::string pickModeHint(SubDMode mode, const ON_Geometry& g);

}  // namespace dn
