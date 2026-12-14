// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66S-1: the scale-free tools (core/ScaleTools.h) on a document's objects: which scale, pieces from objects and
// blocks, adding placed pieces, an object's volume, centroid and area. The commands and the nodes share these.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/ScaleTools.h"
#include "core/Scales.h"

namespace dn::scaletools {

// The scale written ("Jewelry" ... or "Auto": the one the objects' size reads as, `guessed` set); unknown names are
// Auto too.
const scales::Scale& resolveScale(const std::string& name, const Document& doc, const std::vector<ObjectId>& ids, bool* guessed = nullptr);
// The same from a size alone (model units: the diagonal of what the tool works on).
const scales::Scale& resolveScale(const std::string& name, double diagonalModel, ON::LengthUnitSystem units, bool* guessed = nullptr);
// "Scale=Architecture (Auto, from the 32 m target)" / "Scale=Jewelry".
std::string scaleWords(const scales::Scale& s, bool guessed, double diagonalModel, ON::LengthUnitSystem units);

// An object's geometry in world (a block instance: its pieces placed).
std::vector<std::shared_ptr<const ON_Geometry>> objectParts(const Document& doc, ObjectId id);
std::vector<ON_3dPoint> objectPoints(const Document& doc, ObjectId id, size_t most = 6000);
ON_BoundingBox objectsBox(const Document& doc, const std::vector<ObjectId>& ids);
// A piece's shape: a gem's own; else its frame when it was turned or placed (axes not the world's), else its box in
// `axes` (z along its thinnest side when it is flat).
std::optional<PieceShape> objectShape(const Document& doc, ObjectId id, const ON_Plane& axes);
// A piece to place: this object (or block).
std::optional<PieceSource> sourceFromObject(const Document& doc, ObjectId id, const ON_Plane& axes);
// The scale's own piece (or the kind asked for), sizes in model units (`toModel`: the scale's unit to the model's).
PieceSource defaultSource(const scales::Scale& s, double mmToModel, std::optional<PieceSource::Kind> kind = std::nullopt);
// Adds the placed pieces (each with its frame; a block as instances), names them "<name> / <n>"; their ids.
std::vector<ObjectId> addPieces(Document& doc, const PieceSource& src, const std::vector<Placement>& places, const std::string& name);

// A closed solid's volume (model units^3) and centroid; false for an object that is not closed.
bool objectVolume(const Document& doc, ObjectId id, double& volume, ON_3dPoint& centroid);
// Its surface area (model units^2) and its area seen from above `plane` (its footprint, the outline of its points).
double objectArea(const Document& doc, ObjectId id);
double footprintArea(const std::vector<ON_3dPoint>& points, const ON_Plane& plane);
// The density for an object: a gem's stone, else `fallback` (g/cm3).
double objectDensity(const Document& doc, ObjectId id, double fallback);

// A copy moved by `xf`; one a stretch cannot take as it is (a circle, a turned surface, an extrusion) is made NURBS first.
// Null when it cannot be moved at all.
std::unique_ptr<ON_Geometry> transformed(const ON_Geometry& g, const ON_Xform& xf);

// Whether a name has one of these words (any case).
bool nameHasWord(const std::string& name, const std::vector<std::string>& words);

}  // namespace dn::scaletools
