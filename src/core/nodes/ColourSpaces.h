// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Colour spaces for the colour nodes (batch 24 card M, docs/commands/mesh_display_nodes.md): sRGB (0..1 each, gamma
// encoded as screens show it), HSL and HSV (hue 0..1 round the wheel), CMYK, CIE XYZ (D65 white, Y 0..1), CIE L*a*b*
// and its polar form LCH (L 0..100, hue 0..1). Standard published formulas, our own code. Values out of range are
// clamped when a colour is made.

#include <array>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn::nodes::colours {

using RGB = std::array<double, 3>;  // red, green, blue 0..1

ON_Color make(const RGB& rgb, double alpha = 1);  // alpha 0..1 (1 opaque)
RGB rgbOf(const ON_Color& c);
double alphaOf(const ON_Color& c);  // 0..1, 1 opaque

RGB fromHSL(double h, double s, double l);
RGB fromHSV(double h, double s, double v);
std::array<double, 3> toHSL(const RGB& c);
std::array<double, 3> toHSV(const RGB& c);
RGB fromCMYK(double c, double m, double y, double k);
RGB fromXYZ(double x, double y, double z);
std::array<double, 3> toXYZ(const RGB& c);
RGB fromLab(double l, double a, double b);
std::array<double, 3> toLab(const RGB& c);
RGB fromLCH(double l, double c, double h);

// A colour along stops at parameters (sorted by parameter): before the first the first colour, after the last the last,
// between two blended (in RGB, with alpha).
ON_Color gradientAt(const std::vector<std::pair<double, ON_Color>>& stops, double t);

}  // namespace dn::nodes::colours
