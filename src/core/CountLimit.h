// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 58G (docs/commands/batch58_scores.md, items 1-7): a count of pieces, tiles or turns estimated from the sizes
// before anything is made, and refused past a limit with a word on the units. A millimetre-sized default (a scale's
// jewelry, a guide's numbers written in millimetres) in a metre model asks for a million pieces: that used to run out
// of memory and close Sophicfire; now nothing is done and the reply says why.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace dn {

// The most pieces (gems, packed pieces, relief tiles, rope turns ...) one call makes.
constexpr double kMostPieces = 20000;

// "That would make about 1.2 million gems (more than 20000)" plus a hint on the units and sizes, or empty when `n` is
// within `most`. `what` is the plural ("gems", "tiles").
inline std::string tooMany(double n, const char* what, double most = kMostPieces)
{
    if (!(n > most) && std::isfinite(n)) return {};
    char buf[96];
    if (!std::isfinite(n) || n >= 1e9) std::snprintf(buf, sizeof buf, "over a billion");
    else if (n >= 1e6) std::snprintf(buf, sizeof buf, "about %.1f million", n / 1e6);
    else std::snprintf(buf, sizeof buf, "about %.0f", n);
    char most_[32];
    std::snprintf(most_, sizeof most_, "%.0f", most);
    return std::string("That would make ") + buf + " " + what + " (more than " + most_ +
           "), so nothing was made. Sizes far too small for the object usually mean the units are not the ones meant: "
           "a size in millimetres (a Jewelry scale's, or numbers written for a millimetre model) in a metre model is a "
           "thousand times too small. Check the model's units (get_state 'units'; Units changes them), or give larger "
           "sizes or a smaller area.";
}

// Buildings (card 58G, item 7): a mass or a building kilometres across or high, measured in metres, is almost always
// drawn in the wrong units (36000 meant as millimetres in a metre model). Empty when it is within 5 km across and
// 1.5 km high; else why nothing was made. `what`: "The mass", "The buildings".
inline std::string tooBigForBuildings(double acrossMetres, double highMetres, const char* what)
{
    if (acrossMetres <= 5000 && highMetres <= 1500) return {};
    char buf[200];
    std::snprintf(buf, sizeof buf, "%s %.1f km across and %.1f km high in this model's units", what, acrossMetres / 1000, highMetres / 1000);
    return std::string(buf) +
           ": far beyond any building, so nothing was made. Numbers written for a millimetre model in a metre model are a "
           "thousand times too large: check the model's units (get_state 'units'; Units changes them) and give the sizes "
           "in those units.";
}

// Card 58G (item 15): a piece only a few tolerances across (letters 5 high where the tolerance is 0.001: millimetres
// in a metre model) cannot be made: the words that say so. Empty when `size` is over 50 tolerances.
inline std::string tooSmallForTolerance(double size, double tol, const char* what)
{
    if (!(tol > 0) || size > 50 * tol) return {};
    char buf[200];
    std::snprintf(buf, sizeof buf, " %s only %g across, against the model's tolerance %g: too small to make.", what, size, tol);
    return std::string(buf) +
           " Sizes in millimetres (a Jewelry scale's, or numbers written for a millimetre model) in a metre model are a "
           "thousand times too small: check the model's units (get_state 'units'; Units changes them) or give larger sizes.";
}

// Card 77N: the tolerance to ask for when the finest part made is `feature` across: a power of ten, about a hundredth of it.
inline std::string toleranceFor(double feature)
{
    const int e = int(std::floor(std::log10(std::max(feature, 1e-6) / 100) + 1e-9));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", e < 0 ? -e : 0, std::pow(10.0, e));
    return buf;
}

// Card 77N: work whose finest part (a lattice's bar, a bead, a hinge's pin) is under two tolerances: the model counts its
// two sides as one and nothing can be joined or thickened, which took over a minute to find out (a metre model turned to
// millimetres keeps its tolerance: 0.001 m is 1 mm). Says so before anything is made, with the tolerance to set; empty when
// it is fine enough. `what`: "The lattice's bars are".
inline std::string toleranceTooCoarse(double feature, double tol, const char* what)
{
    if (!(tol > 0) || !(feature > 0) || feature >= 2 * tol) return {};
    char buf[260];
    std::snprintf(buf, sizeof buf, "%s %g across, finer than the model's tolerance (%g) can hold, so nothing was made. Set a finer tolerance first: Units Tolerance=", what,
                  feature, tol);
    return std::string(buf) + toleranceFor(feature) + " (Undo puts it back), or give sizes meant for this model's units.";
}

}  // namespace dn
