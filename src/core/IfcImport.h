// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// IFC import: building elements with a readable shape come in as meshes. Units are scaled to the document.
// Name, IfcType and IfcDescription are kept as the object's name and user text.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

bool importIfc(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report);

}  // namespace dn
