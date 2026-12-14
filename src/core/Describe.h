// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What (docs/commands/query.md): an object described in words, a few lines each: its kind, whether it is valid, its
// parts (each face of a polysurface, each segment of a polycurve) and its bounding box.

#include <string>

namespace dn {

class Document;
struct Object;

std::string describeObject(const Document& doc, const Object& o);

}  // namespace dn
