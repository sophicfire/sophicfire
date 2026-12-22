// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// IFC4 export: units follow the document, Project/Site/Building/Storey are written in full,
// a block instance is one IfcElementAssembly, user text IfcName / IfcType / IfcDescription is kept.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

bool exportIfc(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality,
               std::string& report);

}  // namespace dn
