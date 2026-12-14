// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 43A (docs/commands/nodes_attributes.md, docs/commands/batch43_plan.md): values carried by each point, face, face
// corner or edge of a geometry value, or by the whole of it (attributes), and named subsets of its elements (groups,
// which are attributes of 0/1 flags).
//
// Storage. A geometry value is a std::shared_ptr<const ON_Geometry>. Attributes ride on that pointer: a geometry with
// attributes is the same ON_Geometry held through a small holder (an aliasing shared_ptr whose control block is the
// holder's), so Value, Data, Tree and every kind that only passes a geometry along are unchanged and carry the
// attributes for free, and a geometry without any costs nothing. The attributes are columns: one contiguous array per
// attribute (numbers, integers, vectors, text, colours or flags), each column shared (std::shared_ptr<const Column>), so
// a node that changes one attribute copies that column only and shares the rest, and a node that passes the geometry
// through unchanged copies nothing (copy on write). 43B's per-element code reads and writes whole columns; 43C's loops
// hand the same values round.
//
// Element numbering (what an index means):
//   Mesh    points: its vertices; faces: its faces; corners: each face's corners, face after face (3 or 4 each);
//           edges: each pair of points a face joins, in the order the faces first meet them.
//   SubD    points, faces, corners: the control net's (subdNet(), as the SubD nodes number them); edges: net.edges().
//   Brep    points: its vertices (m_V); faces: m_F; edges: m_E; corners: each face's outer loop's vertices. An extrusion or a
//           surface counts as its brep form. Other geometry (text, a transform's holder ...) takes no attributes over.
//   Curve   points: its NURBS form's control points. Point cloud: its points. Point object: one point.
//   Every geometry has the whole (Detail), one element.

#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeValue.h"
#include "opennurbs.h"

namespace dn::nodes::attr {

enum class Domain { Point, Vertex, Face, Edge, Detail };
enum class AType { Number, Integer, Vector, Text, Colour, Flag };  // Flag: a group (0/1)

// "point", "corner", "face", "edge", "whole" and back (also "vertex", "detail", "prim"/"primitive" for face, "points" ...).
const char* domainWord(Domain d);
std::optional<Domain> readDomain(const std::string& text);
// "number", "integer", "vector", "text", "colour", "group" and back ("float", "int", "string", "color", "flag" ...).
const char* typeWord(AType t);
std::optional<AType> readType(const std::string& text);

// One attribute: its values, one per element of its domain, in one array of its type.
struct Column {
    std::string name;
    Domain domain = Domain::Point;
    AType type = AType::Number;
    std::vector<double> num;           // Number
    std::vector<long long> ints;       // Integer
    std::vector<ON_3dVector> vec;      // Vector
    std::vector<std::string> txt;      // Text
    std::vector<ON_Color> col;         // Colour
    std::vector<unsigned char> flag;   // Flag (group membership)

    size_t size() const;
    // Element i as a node value (a group's flag as a switch).
    Value value(size_t i) const;
    // Element i set from a node value (converted to the column's type; false when it cannot be).
    bool set(size_t i, const Value& v);
    // As many elements as `n`, new ones the type's default (0, (0,0,0), "", black, out of the group).
    void resize(size_t n);
    // A number for each element (vectors: their length; text: what reads as a number, else 0; colours: grey level).
    double numberAt(size_t i) const;
    // Element `from` of `src` (a column of the same type) copied into element i.
    void copyFrom(size_t i, const Column& src, size_t from);
    bool isGroup() const { return type == AType::Flag; }
};
using ColumnPtr = std::shared_ptr<const Column>;

// A geometry's attributes: names are unique across domains (setting "h" on faces replaces "h" on points).
struct Attributes {
    std::vector<ColumnPtr> columns;

    const Column* find(const std::string& name) const;
    ColumnPtr findPtr(const std::string& name) const;
    bool empty() const { return columns.empty(); }
    // A copy with this column added (or put in place of the one with its name); the other columns are shared.
    std::shared_ptr<Attributes> with(ColumnPtr c) const;
    std::shared_ptr<Attributes> without(const std::string& name) const;

    Attributes();
    Attributes(const Attributes& o);
    ~Attributes();
};
using AttrPtr = std::shared_ptr<const Attributes>;

// How many attribute sets exist (any). The evaluator only looks for attributes to carry when there are some, so graphs
// without attributes cost nothing.
long liveAttributeSets();

using GeomPtr = std::shared_ptr<const ON_Geometry>;
// The attributes a geometry carries (null: none).
AttrPtr attributesOf(const GeomPtr& g);
AttrPtr attributesOf(const Value& v);
// The same ON_Geometry carrying these attributes (null or empty attributes: a plain pointer to it, the attributes gone).
GeomPtr withAttributes(const GeomPtr& g, AttrPtr a);
Value withAttributes(const Value& v, AttrPtr a);
// The geometry's own pointer (without any holder).
GeomPtr bareGeometry(const GeomPtr& g);

// ---- elements
// How many elements of a domain the geometry has (Detail: 1; a domain it does not have: 0).
size_t elementCount(const ON_Geometry& g, Domain d);
bool hasDomain(const ON_Geometry& g, Domain d);
// Where each element is (a face's or edge's centre, a corner's point, the whole's bounding box centre).
std::vector<ON_3dPoint> elementPositions(const ON_Geometry& g, Domain d);
// Each element's normal (points and corners: the mean of the faces round them; edges and curves: zero).
std::vector<ON_3dVector> elementNormals(const ON_Geometry& g, Domain d);
// The points each element of the domain uses (a face's corners' points, an edge's two, a corner's one; a point: itself).
std::vector<std::vector<int>> elementPoints(const ON_Geometry& g, Domain d);
// Each element's neighbours: points joined by an edge, faces sharing an edge, edges sharing a point, corners of the
// same point; on a curve the points before and after.
std::vector<std::vector<int>> elementNeighbours(const ON_Geometry& g, Domain d);
// Elements on an open boundary (points and edges on a naked edge, faces with one).
std::vector<unsigned char> boundaryElements(const ON_Geometry& g, Domain d);

// ---- columns made and checked
// A new column of `n` elements (each the type's default, or `fill` when given).
std::shared_ptr<Column> makeColumn(const std::string& name, Domain d, AType t, size_t n, const Value* fill = nullptr);
// The attributes whose columns match the geometry's element counts; the others' names in `dropped`.
AttrPtr fitted(const ON_Geometry& g, const AttrPtr& a, std::vector<std::string>* dropped = nullptr);

// ---- carrying over (the evaluator, for kinds that do not handle attributes themselves)
// The attributes for `dst`, made from the geometries a run was given (`sources`): shared as they are when `dst` has the
// same element counts as one source of its kind (a transform, a copy); else taken from the nearest element of the sources
// (`byNearest` set); attributes of a domain `dst` does not have are left out (their names in `dropped`).
// `share` false: always by nearest (Transfer Attribute, a geometry made again from kept elements).
AttrPtr carry(const std::vector<GeomPtr>& sources, size_t pairWith, const ON_Geometry& dst, bool& byNearest, std::vector<std::string>& dropped,
              bool share = true);

// Card 43C: the geometry keeping only these points or faces (`keep`: one flag per element of `d`, Point or Face), its
// attributes following as Delete by Group's do (KindsAttributes.cpp). Null with `error` when it cannot be made, null
// with no error when nothing is left.
GeomPtr keepOnly(const GeomPtr& g, Domain d, const std::vector<unsigned char>& keep, std::string& error);

// ---- in the 3dm file (bake, Pick from Model)
constexpr const wchar_t* kUserStringKey = L"sophicfire.attributes";
// The attributes as text (a JSON object; number, integer, vector and colour columns as base64 of their bytes).
std::string toFileText(const Attributes& a);
AttrPtr fromFileText(const std::string& text, std::string* why = nullptr);
// Writes them into the geometry's user strings (none: the key removed).
void storeInGeometry(ON_Geometry& g, const Attributes* a);
// What a geometry read from a file carries, fitted to its element counts (null: none).
AttrPtr loadFromGeometry(const ON_Geometry& g, std::vector<std::string>* dropped = nullptr);

// ---- nearest points (a k-d tree)
class NearestPoints {
public:
    explicit NearestPoints(std::vector<ON_3dPoint> pts);
    int nearest(const ON_3dPoint& p) const;  // -1 when empty
    // Up to k nearest (closest first).
    std::vector<int> nearestK(const ON_3dPoint& p, int k) const;
    // Card 43B: up to k nearest within `radius` (closest first; equally far: the lower number first).
    std::vector<int> within(const ON_3dPoint& p, double radius, int k) const;
    size_t size() const { return m_pts.size(); }

private:
    void searchK(int lo, int hi, int depth, const ON_3dPoint& p, size_t k, std::vector<std::pair<double, int>>& heap, double bound) const;
    std::vector<ON_3dPoint> m_pts;
    std::vector<int> m_idx;
    void build(int lo, int hi, int depth);
    void search(int lo, int hi, int depth, const ON_3dPoint& p, int& best, double& bestD) const;
};

}  // namespace dn::nodes::attr
