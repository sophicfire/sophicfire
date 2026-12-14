// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39I (docs/commands/callout.md): Callout, a note label put in the 3D scene: a point it points at, a scope (parts of
// an object, a whole object, or a region: an exact sphere or a closed polyhedron edited like control points), a kind
// (Change, Keep, Ask), a short text and replies. Callouts are not objects: they live in the document beside the objects
// (one undo step per change), are kept in the 3dm file as the document user string DNURBS.Callouts (JSON), and are
// drawn by the viewports on top of everything, apart from the app's own annotations.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

#include "core/nodes/Json.h"

namespace dn {

class Document;
struct Object;

enum class CalloutKind { Change, Keep, Ask };
enum class CalloutScope { None, Faces, Edges, Vertices, Object, Region };

const char* calloutKindName(CalloutKind k);   // "change", "keep", "ask"
const char* calloutScopeName(CalloutScope s);  // "none", "faces", "edges", "vertices", "object", "region"
std::optional<CalloutKind> calloutKindFrom(const std::string& name);  // any case; "Change", "keep" ...

// A closed polyhedron: points and flat-ish polygon faces (indices into the points, counterclockwise seen from outside).
struct Polyhedron {
    std::vector<ON_3dPoint> points;
    std::vector<std::vector<int>> faces;
    bool empty() const { return points.empty(); }
    bool operator==(const Polyhedron& o) const { return points == o.points && faces == o.faces; }
};

// A callout's region: an exact sphere (the quick round one), a polyhedron (Prism, a sphere turned into points, an
// object's shape), or a cage (Box: a lattice of control points as CageEdit's box cage makes, core/Cage.h; degree 1 has
// flat sides between the points, 3 smooth ones). The cage deforms nothing: it is only the region's shape.
struct CalloutRegion {
    enum class Shape { None, Sphere, Polyhedron, Cage } shape = Shape::None;
    ON_3dPoint centre = ON_3dPoint::Origin;  // Sphere
    double radius = 0;                       // Sphere
    Polyhedron poly;                         // Polyhedron
    int cageCount[3] = {2, 2, 2};            // Cage: control points along its x, y, z
    int cageDegree = 1;                      // Cage: 1 or 3 (less where there are fewer points)
    std::vector<ON_3dPoint> cagePoints;      // Cage: point (i, j, k) at (i * ny + j) * nz + k
    ON_Plane cagePlane = ON_xy_plane;        // Cage: the plane it was made on (for list; the points say the shape)
    bool operator==(const CalloutRegion& o) const
    {
        return shape == o.shape && centre == o.centre && radius == o.radius && poly == o.poly && cagePoints == o.cagePoints &&
               cageDegree == o.cageDegree && cageCount[0] == o.cageCount[0] && cageCount[1] == o.cageCount[1] && cageCount[2] == o.cageCount[2];
    }
    // The points edited like control points (a polyhedron's or a cage's; none for a sphere).
    std::vector<ON_3dPoint>* points()
    {
        return shape == Shape::Polyhedron ? &poly.points : shape == Shape::Cage ? &cagePoints : nullptr;
    }
    const std::vector<ON_3dPoint>* points() const { return const_cast<CalloutRegion*>(this)->points(); }
};

// A cage region on `plane` over (x0..x1, y0..y1, z0..z1) in its coordinates, `counts` points each way (2..6), degree 1
// or 3. Made with CageEdit's makeCage (core/Cage.h).
CalloutRegion cageRegion(const ON_Plane& plane, double x0, double x1, double y0, double y1, double z0, double z1, const int counts[3], int degree);
// The cage as a NURBS cage (clamped, even knots over 0..1); false when the region is not a valid cage.
bool cageOf(const CalloutRegion& r, ON_NurbsCage& out);
// The cage's boundary sampled `n` x `n` on each side as a closed polyhedron (drawing, and the fallback inside test).
Polyhedron cageBoundary(const CalloutRegion& r, int n = 6);
// The cage's lattice lines between its control points (for drawing).
std::vector<std::pair<int, int>> cageLatticeLines(const CalloutRegion& r);
// Where q lies in the cage's parameters (Newton from the nearest of a sampled grid); nothing when it did not converge.
std::optional<ON_3dPoint> cageParameters(const ON_NurbsCage& c, const ON_3dPoint& q);

// One part of the scope: its index when the callout was made (or last re-found) and a condition that finds it again
// after edits. A polysurface's faces and edges: card 35L-B's find_again `where`. A SubD's parts (card CALL-SUBD): the
// index list_faces / list_edges / list_vertices give, and `name` its lasting name (face@12, edge@40, vertex@7: the
// openNURBS component id, which SubD edits keep). A mesh's (faces by m_F, edges and vertices by its topology, as
// list_faces ... number them): `where` {"centre": [x,y,z], "normal": [x,y,z]}, found again near there when the index
// no longer fits.
struct CalloutPart {
    int index = -1;
    json::Value where;
    std::string says;  // the condition in words ("planar face, at z 10", "SubD face@12")
    std::string name;  // a SubD part's lasting name; empty for others
};

struct CalloutReply {
    std::string author;  // "user" or "ai"
    std::string text;
};

struct Callout {
    int number = 0;  // 1, 2, 3 ... in the document, never used again
    CalloutKind kind = CalloutKind::Change;
    bool done = false;
    std::string text;
    std::string author = "user";  // who put it: "user" or "ai"
    ON_3dPoint anchor = ON_3dPoint::Origin;
    CalloutScope scope = CalloutScope::None;
    std::uint64_t object = 0;     // the object of a Faces / Edges / Vertices / Object scope (document id)
    ON_UUID objectUuid = ON_nil_uuid;  // its lasting id (the file keeps this)
    std::vector<CalloutPart> parts;
    CalloutRegion region;
    std::vector<CalloutReply> replies;
    double bubbleDx = 0, bubbleDy = 0;  // where the bubble was dragged to (pixels from its default place); 0, 0: default
    // The camera when it was made (eye and target), for whoever reads it later.
    ON_3dPoint eye = ON_3dPoint::UnsetPoint, target = ON_3dPoint::UnsetPoint;
    json::Value targetValue;  // second version (§8): a target value; kept null for now
};

struct CalloutSet {
    std::vector<Callout> items;
    int nextNumber = 1;  // kept in step by takeNumber (and written to the file); 1 in a new document
    bool empty() const { return items.empty(); }
    // Card 39I2: the number for a new callout: one past the highest there now, so the command line, the Callouts panel
    // and the viewports always agree with the list (1 in a new document; numbers of deleted callouts past the highest
    // are used again, ones in the middle stay free). Never one a callout there has.
    int takeNumber();
    const Callout* find(int number) const;
    Callout* find(int number);
    int openCount() const;  // not done
};

// ---- the file: JSON (object ids are written as the objects' lasting ids)
json::Value calloutsToJson(const CalloutSet& set);
std::string calloutsText(const CalloutSet& set);
// Read back; objects found again by their lasting ids in `doc` (null doc: ids left as they are).
CalloutSet calloutsFromText(const std::string& text, const Document* doc);

// ---- regions
// A box: the rectangle (x0..x1, y0..y1) on `plane`, from z0 to z1 along its normal: 8 points, 6 faces.
Polyhedron boxPolyhedron(const ON_Plane& plane, double x0, double x1, double y0, double y1, double z0, double z1);
// A prism: the polygon `outline` (points on or near `plane`, at least 3) swept `height` along the plane's normal.
Polyhedron prismPolyhedron(const ON_Plane& plane, const std::vector<ON_3dPoint>& outline, double height);
// A sphere as about 26 points (two poles and three rings of eight), to be edited freely.
Polyhedron spherePolyhedron(const ON_3dPoint& centre, double radius);
// A closed object's shape, coarsely meshed (at most `maxPoints` points); empty when it is not closed or too fine.
Polyhedron polyhedronFromObject(const Object& o, int maxPoints = 200);

// Whether every edge is shared by exactly two faces, once each way (a closed, consistently turned surface).
bool polyhedronClosed(const Polyhedron& p);
// Whether two faces that share no point cross each other (the shape folded through itself).
bool polyhedronFolded(const Polyhedron& p);
// The winding number of the surface about `q` (about 1 inside, 0 outside; non-convex shapes work).
double polyhedronWinding(const Polyhedron& p, const ON_3dPoint& q);
bool regionContains(const CalloutRegion& r, const ON_3dPoint& q);
ON_BoundingBox regionBox(const CalloutRegion& r);
// The polyhedron's edges (each once, i < j).
std::vector<std::pair<int, int>> polyhedronEdges(const Polyhedron& p);
// A point put in the middle of the edge (i, j) (in both faces that have it); false when there is no such edge.
bool polyhedronInsertPoint(Polyhedron& p, int i, int j, int* added = nullptr);
// Point k taken away: the faces round it merged into one; false (unchanged) when the shape would not stay closed or
// would have fewer than 4 points.
bool polyhedronDeletePoint(Polyhedron& p, int k);
// The centre of its points.
ON_3dPoint polyhedronCentre(const Polyhedron& p);

// ---- scope and contents now
// The scope's parts as they are now: each part's index found again by its condition. `missing` gets a line for each
// part no longer there; `moved` true when an index changed.
struct ResolvedScope {
    bool objectThere = false;
    std::vector<int> indices;
    std::vector<std::string> names;  // a SubD's: each index's lasting name (face@12 ...), beside `indices`; else empty
    std::vector<std::string> missing;
    bool moved = false;
};
ResolvedScope resolveScope(const Document& doc, const Callout& c);

// What a region holds now: per object, whether wholly or partly inside, and its faces / edges / vertices whose middles
// are inside (polysurfaces), or how many of its points (meshes, curves ...).
struct RegionContent {
    std::uint64_t object = 0;
    bool whole = false;
    std::vector<int> faces, edges, vertices;
    int pointsInside = 0, pointsTested = 0;
};
std::vector<RegionContent> regionContents(const Document& doc, const CalloutRegion& r);

// The part's condition to find it again (faces / edges of a polysurface; a SubD's lasting name; a mesh part's place).
// `index`: a polysurface's brep index; a SubD's or a mesh's as list_faces / list_edges / list_vertices number them.
CalloutPart calloutPartOf(const Document& doc, std::uint64_t object, CalloutScope scope, int index);

// Card CALL-SUBD: a click's `part` (Input::part) as the scope's index: a SubD face's or edge's component id made the
// index list_faces / list_edges give (-1 when the SubD has no such part); other objects' as it is.
int calloutPartIndexFromPick(const Document& doc, std::uint64_t object, CalloutScope scope, int part);
// The object's vertex nearest `at`: a polysurface's brep vertex, a mesh's topology vertex, a SubD's vertex where it
// is shown (its limit point, or its control point when the net is shown); -1 when there is none.
int calloutNearestVertex(const Document& doc, std::uint64_t object, const ON_3dPoint& at);
// A part's middle (a face's centre, an edge's midpoint, a vertex); unset when there is no such part.
ON_3dPoint calloutPartPoint(const Document& doc, std::uint64_t object, CalloutScope scope, int index);
// How a part is drawn highlighted: a SubD's or a mesh's face as triangles (a SubD's where it shows: its patch of the
// smooth surface) and its outline; an edge as a line; a vertex as a dot. A polysurface's face: its edges as lines.
struct CalloutPartShape {
    std::vector<std::array<ON_3dPoint, 3>> triangles;
    std::vector<std::vector<ON_3dPoint>> lines;
    std::vector<ON_3dPoint> dots;
};
void calloutPartShape(const Document& doc, std::uint64_t object, CalloutScope scope, int index, CalloutPartShape& out);
// A part said for the AI and the panel: "face@12" (SubD), "mesh face 5", "face 5" (polysurface).
std::string calloutPartLabel(const Document& doc, std::uint64_t object, CalloutScope scope, int index);

// callouts list: one callout as JSON for MCP (scope re-resolved, region contents).
json::Value calloutInfo(const Document& doc, const Callout& c);
// A region given as JSON: {"centre":[..],"radius":r} (sphere), {"min","max","plane"?} (box) or {"points","faces"}
// (polyhedron); `key` says which ("sphere", "box", "polyhedron"). Nothing with `why` when it is wrong.
std::optional<CalloutRegion> regionFromJson(const std::string& key, const json::Value& v, std::string* why);
json::Value regionToJson(const CalloutRegion& r);

}  // namespace dn
