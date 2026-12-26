// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// STEP and IGES files read and written with OCCT (docs/commands/step_iges.md, card STEP-IGES): OCCT's readers and
// writers that keep names, colours and layers (its XCAF document), the shapes carried to and from openNURBS by
// OcctConvert. The core does not link OCCT: the program installs these with dn::setCadExchange (installCadExchange).

#include <string>
#include <vector>

#include "core/CadExchange.h"

namespace dn::occt {

// The file's solids, shells, curves and points, in millimeters (OCCT converts from the file's unit as it reads). An
// assembly's parts come in place, one piece for each place a part is used. Faces that belong to no shell are sewn
// together where their edges meet (options.sew); a closed result is a solid.
CadReadResult readCad(const std::string& path, bool iges, const CadReadOptions& options);

// The items written with their names, colours and layers; the numbers as they are, the file saying options.units (a
// unit these files cannot name: scaled to millimeters, and the result says so).
CadWriteResult writeCad(const std::string& path, bool iges, const std::vector<CadWriteItem>& items, const CadWriteOptions& options);

void installCadExchange();

}  // namespace dn::occt
