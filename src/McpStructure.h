// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39L (docs/commands/batch39_plan.md): the window's side of the model's part structure (core/PartStructure.h):
// control channel cmd "logic", action "structure". MainWindowControl.cpp sends it here (one line).
//   op get      the structure kept with the model (document text DNURBS.Structure), its parts' objects, the check
//   op set      structure= (a plan's structure level, read again here); map={part: [ids]} the plan's own objects;
//               keep=true stores it (else only the answer: a preview); tag=true writes each matched object's part on it
//               (its user text DNURBS.Part, one undo step) so it follows the object through booleans
//   op check    the relations and counts (structure= to check one not kept)
//   op changed  the check's summary when the structure's objects changed since it was last said (else nothing)

#include <QJsonObject>

namespace dn {
class Document;
}

QJsonObject mcpStructureRequest(dn::Document& doc, const QJsonObject& req);
