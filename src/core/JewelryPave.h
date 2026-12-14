// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Pavé, prongs and bezels (docs/commands/jewelry.md, batch 18, step two): stones packed over a face, the metal claws
// that hold them and the rims round them. See core/Jewelry.h for the gems themselves.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Jewelry.h"
#include "opennurbs.h"

namespace dn {

// ---------------------------------------------------------------- Pave

// Pave: round gems packed over one face of a brep, inside its trims (or inside `boundary`, a closed curve over the face,
// pulled onto it). Hexagonal packing at MaxSize, then relaxed apart and the room left filled with smaller gems down to
// MinSize. Gems keep `gap` mm apart and from the edge `margin` mm; sizes are rounded down to `step` mm. Distances are in
// mm (the face in model units, `scale` model units per mm).
struct PaveSettings {
    double minSize = 1.0, maxSize = 1.5, gap = 0.2;
    double margin = 0.1;  // from the boundary (mm)
    double step = 0.05;   // sizes rounded down to this (0: as they come)
    double depth = 0;     // the girdle this far below the face (mm)
    bool flip = false;    // the gems on the face's other side
};
struct PaveGem {
    ON_3dPoint at;       // on the face
    ON_3dVector normal;  // out of the face (flipped when asked)
    double size = 0;     // mm
};
std::vector<PaveGem> paveFace(const ON_BrepFace& face, const ON_Curve* boundary, const PaveSettings& s, double scale,
                              std::string* why = nullptr);

// ---------------------------------------------------------------- Prongs

enum class ProngShape { Round, Claw, V };
const char* prongShapeName(ProngShape s);
std::optional<ProngShape> prongShapeNamed(const std::string& text);
struct ProngSettings {
    int count = 4;
    double height = 0;     // above the girdle's top (mm); 0: 60% of the crown
    double diameter = 0.7; // mm
    double below = 0;      // how far below the culet the prong goes on (mm; 0: to the culet)
    ProngShape shape = ProngShape::Round;
    bool shared = false;   // pavé: neighbouring gems share prongs
    double angle = 0;      // degrees the first prong is turned from the default (between corners)
};
// One prong: a solid standing along `axis` from `base` up `length` (model units), its tip round.
struct Prong {
    ON_3dPoint base;
    ON_3dVector axis;     // unit
    double length = 0;    // model units, base to tip
    ON_3dVector outward;  // across the axis, away from the gem (V prongs open the other way)
    std::vector<int> gems;  // which gems (indices into the input) it holds
};
// Where the prongs go on these gems (each counted alone, or shared between neighbours).
std::vector<Prong> prongLayout(const std::vector<GemInfo>& gems, const ProngSettings& s);
// A prong's solid (model units; `scale` model units per mm for the diameter).
std::unique_ptr<ON_Brep> prongSolid(const Prong& p, const ProngSettings& s, double scale);

// ---------------------------------------------------------------- Bezel

// Bezel: a wall of metal round the girdle, `thickness` mm, from `height` mm below its top up to a little over the crown,
// its top edge leaning in over the stone by `lip` mm. height 0: down to halfway down the pavilion.
struct BezelSettings {
    double height = 0, thickness = 0.5, lip = 0.2;
};
std::unique_ptr<ON_Brep> bezelSolid(const GemInfo& gem, const BezelSettings& s);
// The heights (mm, in the gem's frame) of the bezel's top and bottom.
double bezelTop(const GemSpec& g, const BezelSettings& s);
double bezelBottom(const GemSpec& g, const BezelSettings& s);

}  // namespace dn
