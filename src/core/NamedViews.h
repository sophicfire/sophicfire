// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Named views (docs/commands/named_views.md): a viewport's view kept by name in the document and the 3dm file's named
// view table (so Rhino reads them, and those of a Rhino file are read), with a small picture of it.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct NamedView {
    std::string name;
    ON_3dmView view;                       // the camera, target, lens, parallel or perspective, the construction plane
    std::vector<unsigned char> thumbnail;  // PNG; empty when there is none
};

// The list with `v` saved under its name (replacing one of that name, in its place).
std::vector<NamedView> withNamedView(std::vector<NamedView> list, NamedView v);
// The index of the view named so (any case; '_' for a space too); -1 for none.
int namedViewIndex(const std::vector<NamedView>& list, const std::string& name);
// "View 01", "View 02" ...: the first not in use.
std::string nextNamedViewName(const std::vector<NamedView>& list);

// Base64, for the pictures kept as document user strings in the file.
std::string toBase64(const std::vector<unsigned char>& bytes);
std::vector<unsigned char> fromBase64(const std::string& text);

// The named construction planes in another 3dm file (NamedCPlane Import); false with `error` when it cannot be read.
bool namedCPlanesInFile(const std::string& pathUtf8, std::vector<std::pair<std::string, ON_Plane>>& out, std::string* error = nullptr);

}  // namespace dn
