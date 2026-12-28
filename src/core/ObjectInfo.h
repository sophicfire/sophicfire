// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Object details for AI clients (batch 26 card A, docs/commands/mcp_knowledge.md): an object's box and size, its details
// by kind (get_object), and a polysurface's faces and edges by index (list_faces, list_edges). Read only. Numbers are in
// the model's units, kept to 6 significant digits. Face and edge indices are the polysurface's own (into m_F, m_E, from
// 0): the ones DNURBS picks faces and edges by.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;

// A small JSON-like tree (the core does not use Qt): null, true/false, a number, text, a list or a map (keys in order).
struct Info {
    enum class Kind { Null, Bool, Number, Text, List, Map };
    Kind kind = Kind::Null;
    bool flag = false;
    double number = 0;
    std::string text;
    std::vector<Info> list;
    std::vector<std::pair<std::string, Info>> map;

    static Info of(bool v);
    static Info of(double v);  // kept to 6 significant digits
    static Info of(int v);
    static Info of(const std::string& v);
    static Info of(const char* v);
    static Info of(const ON_3dPoint& p);   // [x, y, z]
    static Info of(const ON_3dVector& v);  // [x, y, z]
    static Info listOf(std::vector<Info> items);
    static Info mapOf();

    Info& set(const std::string& key, Info v);  // in a map: added, or the key's value replaced
    const Info* get(const std::string& key) const;
    std::string json() const;  // compact JSON
};

// v kept to 6 significant digits (and -0 and tiny noise under 1e-9 as 0).
double sig6(double v);

// The object's box (world axes, tight: from the shape itself, not its control points); invalid when it has none.
ON_BoundingBox objectBox(const Document& doc, const Object& o);
// {min, max, size} of the box (nothing when the object has no box).
Info boxInfo(const ON_BoundingBox& box);

// The kind get_object and get_scene give: openNURBS's class name without "ON_" ("Brep", "Mesh" ...), with "Cage" for
// CageEdit's cage and "SDF" for an SDF object (batch 30C).
std::string objectKindName(const ON_Geometry& g);

// Batch 30C: why a click (or MCP's select) cannot select the object: locked, hidden, or its layer locked or off (with
// what frees it); empty when it can be.
std::string notSelectableWhy(const Document& doc, const Object& o);

// get_object: the details of one object by its kind.
// 2026-12-27: `measureForm` false leaves out what is worked out from the whole shape and takes long: its openings, a
// SubD's extraordinary points and its NURBS form's seams (0.6 s for each of 75 balloons a script had made, for a row of
// its answer that shows none of it).
Info objectDetails(const Document& doc, const Object& o, bool measureForm = true);

// list_faces / list_edges: up to `limit` (at most 500) rows from index `from`, with "next" when there are more. A
// polysurface (or surface, or extrusion) only; otherwise "error". Each face says whether it is a fillet, as decided
// by core/Features (batch 32B: always given, with the list_features number of the feature listing it).
constexpr int kMaxRows = 500;
// Batch 29C / 30C: list_faces' and list_edges' filters (meshes, SubD and, since 30C, polysurfaces): `normal` leaves the
// parts facing within `angle` degrees of it (an edge: its faces' normals averaged); `near` then puts them nearest the
// point first and keeps `count`. Paged after filtering ("matched" says how many).
struct PartsFilter {
    std::optional<ON_3dPoint> near;
    int count = 10;
    std::optional<ON_3dVector> normal;
    double angle = 30;
    // Card 34C (docs/commands/ai_freeform.md): a mesh's or SubD's parts picked by a condition (core/SubDRegions.h's
    // where): only these indices are listed.
    std::optional<std::vector<int>> only;
    bool any() const { return near || normal || only; }
};
Info listFaces(const Document& doc, const Object& o, int from = 0, int limit = kMaxRows, const PartsFilter& filter = {});
Info listEdges(const Document& doc, const Object& o, int from = 0, int limit = kMaxRows, const PartsFilter& filter = {});

// Batch 32B (docs/commands/ai_native_features.md): for core/Features. The polysurface the object is (an extrusion's
// form kept in `holder`; null for other kinds); whether the faces on the edge's two sides meet tangent (within 2°); a
// face's outward normal at (u, v); the (u, v) of a point in the middle of its trimmed area.
const ON_Brep* polysurfaceOf(const Object& o, std::unique_ptr<ON_Brep>& holder);
bool edgeFacesTangent(const ON_Brep& b, int edge);
ON_3dVector outwardNormalAt(const ON_Brep& b, int face, double u, double v);
ON_2dPoint faceMiddleUv(const ON_Brep& b, int face);

// A point in the middle of the face's trimmed area (list_faces' 'point'); unset for a bad index.
ON_3dPoint faceMiddlePoint(const ON_Brep& b, int face);

}  // namespace dn
