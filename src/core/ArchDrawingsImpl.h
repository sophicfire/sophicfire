// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 57 (docs/commands/batch57_plan.md): helpers shared by the drawing files (ArchDrawings*.cpp, DrawingSheets*.cpp).
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {
class Document;
struct Object;
}

namespace dn::drawings {
struct Drawing;
struct View;
// Card 57B (ArchDrawingsAnnotate.cpp): what is read off the model and written on a drawing.
void annotate(const Document& doc, Drawing& d, const std::vector<View>* set);
// A section's cut line: its own, else through the building's middle along its axis.
std::optional<std::array<ON_3dPoint, 2>> sectionLine(const Document& doc, const View& v);
}  // namespace dn::drawings

namespace dn::drawings::detail {
std::string lower(std::string s);
std::string userText(const Object& o, const std::string& key);
double metre(const Document& doc);  // model units per metre
std::string fmt(const char* f, double v);
std::vector<ON_3dPoint> sampleCurve(const ON_Curve& c, double chord);
}  // namespace dn::drawings::detail
