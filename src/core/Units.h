// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The model's units (the status bar's units button, 2026-11-14): their names, the ones offered, and changing them with
// or without scaling the model.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;

// "Millimeters", "Centimeters", "Meters", "Inches", "Feet" (others by openNURBS's name).
std::string unitsName(ON::LengthUnitSystem u);
// "mm", "cm", "m", "in", "ft" (the status bar's short form; others their name).
std::string unitsShort(ON::LengthUnitSystem u);
// A length or tolerance as typed: 0.001, 0.000001 (no exponent, no bits left by a conversion).
std::string unitsNumber(double v);
// The units the status bar offers, in its order.
const std::vector<ON::LengthUnitSystem>& offeredUnits();
// The model in `to` units, one undo step. With `scale`, every object is scaled about the world origin so it keeps its
// real size (and the absolute tolerance with it); without, the numbers stay and only their meaning changes. Returns
// how many objects were scaled.
int changeModelUnits(Document& doc, ON::LengthUnitSystem to, bool scale);
// Every object scaled by `f` about the world origin (inside the caller's undo step); how many were.
int scaleAllObjects(Document& doc, double f);

}  // namespace dn
