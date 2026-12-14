// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubD face packs (docs/commands/blocks_layers_more.md, SetPerFaceColorByFacePack): the faces sorted into packs, each a
// rectangular grid of quads (the way a SubD's faces are laid out for texturing); a face that is not a quad, or a quad
// that fits in no grid, is a pack of its own.

#include <map>
#include <memory>

#include "opennurbs.h"

namespace dn {

// The pack of each face (by face id), numbered 1, 2, 3 ... A SubD that already carries a packing (a file from Rhino)
// keeps its own; otherwise grids are grown from each quad not yet packed (in face id order) as far as they go west and
// east, then north and south a whole row at a time. A grid does not cross a creased edge, nor an edge touching an
// extraordinary vertex (so a box's sides stay apart).
std::map<unsigned, unsigned> subdFacePacks(const ON_SubD& s);
// How many packs.
unsigned facePackCount(const std::map<unsigned, unsigned>& packs);

// SetPerFaceColorByFacePack: a copy of the SubD with each face coloured by its pack (ON_Color::RandomColor of the pack
// number, as openNURBS colours packs) and the pack numbers set on the faces. `packs` (optional): how many packs.
std::unique_ptr<ON_SubD> subdColouredByFacePack(const ON_SubD& s, unsigned* packs = nullptr);
// A copy without its faces' colours (Clear). Null when it had none.
std::unique_ptr<ON_SubD> subdWithoutFaceColours(const ON_SubD& s);

}  // namespace dn
