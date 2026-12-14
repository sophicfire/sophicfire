// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39H3 (docs/commands/batch39_plan.md): list_faces / list_edges / list_vertices and select_parts take plane= and
// loop= as well as where=. They are made into where='s own keys here (a polysurface's, SubD's and mesh's where read
// them: core/BrepWhere.h, core/SubDRegions.h), so every way in finds the same parts.
//   plane  {"z": 30} (or x, y), or {"origin": [x, y, z], "normal": [x, y, z]} ("point" for "origin"); "tol" inside it
//          is how near counts
//   loop   an edge index, or for a polysurface {"edge": e, "face": f} / {"edge": e, "tangent": true}; with no list
//          and no kind, select_parts picks edges

#include <optional>

#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace dn {
class Document;
}

// The request with plane= and loop= moved into where= (and kind=edges for loop); nothing with `why` when they cannot be
// read. `note`: which loop it was, in words, for a polysurface (empty otherwise).
std::optional<QJsonObject> mcpPlaneLoop(const dn::Document& doc, const QJsonObject& req, QString& why, QString& note);

// Card 39J3: the face names steps could not find again (dn::lostFaceNames, core/ObjectDesign.h), for `state`'s face_names_lost:
// {"serial": n, "lost": [{"serial", "id", "what", "step"} ...]}; MCP's answers say the ones newer than the serial before
// the call.
QJsonObject mcpLostFaceNames(const dn::Document& doc);

// Card 60A (core/PartNames.h): the request with the parts it names by name made into indices: faces / edges / vertices
// lists, face / edge / vertex (a polysurface's names, a SubD's face@12 ...), and names (list_faces / list_edges: only
// those). Strings of digits are indices. Nothing, with `why`, when a name does not resolve (a gone one says the face most
// like it now); `said` gets one line a name ("'top' is face 5").
std::optional<QJsonObject> mcpResolvePartNames(const dn::Document& doc, const QJsonObject& req, QString& why, QStringList& said);
